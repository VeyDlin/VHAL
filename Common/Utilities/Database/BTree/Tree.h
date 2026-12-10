#pragma once
#include <Utilities/Database/BTree/Node.h>
#include <Utilities/Database/BTree/PageCache.h>
#include <Utilities/Database/Storage/SegmentStore.h>
#include <Utilities/Database/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>


// The copy-on-write B+tree. Every change walks one path from the root, writes its new pages as dirty frames of the open batch, and
// leaves the old pages in place for the snapshots that still read them. The operations are the public part; the path code is in Detail.


namespace EBDB::BTree {


// What one tree operation needs from its database. The buffers are the database's; the tree code uses them only within one call, except
// that the separator survives from a child change to the parent that consumes it.
struct TreeContext {
	SegmentStore& store;
	PageCache& cache;
	// Holds one node image. It is twice the frame payload plus one key and the node header: a rebalance joins two nodes before it splits
	// them.
	std::span<uint8> staging;
	// Holds one key: the separator a split hands to the parent.
	std::span<uint8> separator;
	// Object id written into the pages of this tree.
	uint32 objectId = 0;
	// Payload bytes of one frame. A node image never exceeds this except while a rebalance joins two.
	std::size_t nodeCapacity = 0;
	std::size_t maximumKeyBytes = 0;
	std::size_t maximumInlineValueBytes = 0;
	// Checks the leaf values of committed pages of this tree, when they are structured. Null for plain row trees.
	LeafValueCheck leafValueIsValid = nullptr;
};


// Result of a removal. The root changes when the removed key existed; a missing key leaves the tree as it was.
struct RemoveOutcome {
	PageReference root {};
	bool removed = false;
};


// Length of the key and the value of one row that a scan returned.
struct RowLengths {
	std::size_t keyLength = 0;
	std::size_t valueLength = 0;
};


namespace Detail {


// What a change below a node left in its place: one node, or two with a separator between them after a split. removed tells whether the
// change found its key; underflow tells whether the node is under half full.
struct Replacement {
	PageReference first {};
	PageReference second {};
	bool split = false;
	bool underflow = false;
	bool removed = false;
	std::size_t separatorLength = 0;
};


// Where an overfull image is cut: the byte offset where the right half starts, and the entries in the left half.
struct SplitCut {
	std::size_t entryCount = 0;
	std::size_t offset = 0;
};


// Pins the page a reference names. A pending reference names a dirty frame of the open batch, and is accepted only when mayBePending says
// the batch made it: the caller passes true for references the batch wrote, and for references read from a dirty node. A committed page is
// checked against its limits the first time it is pinned from the store.
inline Result<FrameIndex> Acquire(TreeContext& context, const PageReference& reference, bool mayBePending) {
	if (reference.pending) {
		if (!mayBePending || reference.frame >= context.cache.Frames().size()) {
			return ResultStatus::dataCorrupted;
		}
		const FrameState& state = context.cache.State(reference.frame);
		if (!state.occupied || !state.dirty || state.objectId != context.objectId) {
			return ResultStatus::dataCorrupted;
		}
		context.cache.Pin(reference.frame);
		return reference.frame;
	}
	if (reference.address.segmentSequence == PendingSequence) {
		return ResultStatus::dataCorrupted;
	}
	Result<FrameIndex> frame = context.cache.PinCommitted(context.store, reference.address);
	if (!frame) {
		return frame.Error();
	}
	const FrameState& state = context.cache.State(*frame);
	// A frame cached by one tree can be reached by another, through a reference that tree read from its own nodes. The page must belong
	// to this tree on every acquire, cached or not: a check made for another object proves nothing here.
	const bool withLeafRule = context.leafValueIsValid != nullptr;
	if (state.objectId != context.objectId) {
		context.cache.Unpin(*frame);
		return ResultStatus::dataCorrupted;
	}
	const bool checkedHere = state.validated
		&& state.validatedObjectId == context.objectId
		&& state.validatedWithLeafRule == withLeafRule;
	if (!checkedHere) {
		const NodeLimits limits {
			.objectId = context.objectId,
			.maximumKeyBytes = context.maximumKeyBytes,
			.maximumValueBytes = context.maximumInlineValueBytes,
			.leafValueIsValid = context.leafValueIsValid,
		};
		ResultStatus checked = ValidateNode(context.cache.Payload(*frame), state, limits);
		if (checked != ResultStatus::ok) {
			context.cache.Unpin(*frame);
			return ResultStatus::dataCorrupted;
		}
		context.cache.MarkValidated(*frame, context.objectId, withLeafRule);
	}
	return *frame;
}


inline void Release(TreeContext& context, FrameIndex frame) {
	context.cache.Unpin(frame);
}


// Pins a node and checks its level. expectedLevel is the level the parent requires of the node. Without one the node is the root, and its
// level must not exceed MaximumTreeLevel. Each step down lowers the expected level by one, so a search is at most MaximumTreeLevel + 1
// nodes deep whatever the bytes on disk say.
inline Result<FrameIndex> AcquireNode(
	TreeContext& context,
	const PageReference& node,
	std::optional<uint8> expectedLevel,
	bool mayBePending)
{
	Result<FrameIndex> frame = Acquire(context, node, mayBePending);
	if (!frame) {
		return frame.Error();
	}
	const uint8 level = context.cache.State(*frame).level;
	const bool levelFits = expectedLevel ? level == *expectedLevel : level <= MaximumTreeLevel;
	if (!levelFits) {
		Release(context, *frame);
		return ResultStatus::dataCorrupted;
	}
	return *frame;
}


inline PageReference PendingAt(FrameIndex frame) {
	PageReference reference;
	reference.pending = true;
	reference.frame = frame;
	return reference;
}


inline Result<uint8> LevelOf(TreeContext& context, const PageReference& node) {
	Result<FrameIndex> frame = AcquireNode(context, node, std::nullopt, true);
	if (!frame) {
		return frame.Error();
	}
	const uint8 level = context.cache.State(*frame).level;
	Release(context, *frame);
	return level;
}


// The frame that will hold a rewritten node: the node's own dirty frame when the batch already owns it, else a new one. Callers rely on
// this not failing after they have changed the tree below: admission reserved the frames.
inline Result<FrameIndex> TargetFor(TreeContext& context, const std::optional<PageReference>& candidate, uint8 level) {
	if (candidate && candidate->pending) {
		return candidate->frame;
	}
	return context.cache.CreateDirty(level, context.objectId);
}


// Finds where an image that does not fit one node is cut in two: both halves must fit, and among the cuts that do, the most balanced one
// is taken. Such a cut exists whenever a node holds two of the largest entries (checked at open).
inline std::optional<SplitCut> ChooseCut(std::span<const uint8> image, std::size_t capacity) {
	const std::size_t count = NodeCount(image);
	const std::size_t used = NodeUsedBytes(image);
	std::optional<SplitCut> best;
	std::size_t bestImbalance = 0;
	std::size_t offset = NodeHeaderBytes;
	for (std::size_t index = 0; index < count; index++) {
		if (index > 0) {
			const std::size_t leftBytes = offset - NodeHeaderBytes;
			const std::size_t rightBytes = used - offset;
			const bool fits = NodeHeaderBytes + leftBytes <= capacity && NodeHeaderBytes + rightBytes <= capacity;
			const std::size_t imbalance = leftBytes > rightBytes ? leftBytes - rightBytes : rightBytes - leftBytes;
			if (fits && (!best || imbalance < bestImbalance)) {
				best = SplitCut {index, offset};
				bestImbalance = imbalance;
			}
		}
		offset += ReadEntry(image, offset).length;
	}
	return best;
}


// Writes the entries of image from byte offset from to to into a node, with count entries. With emptyFirstKey the first of them loses its
// key: in an internal node the first key is an empty sentinel, and the key moves up to the parent.
inline void WriteRange(
	std::span<uint8> node,
	std::span<const uint8> image,
	std::size_t from,
	std::size_t to,
	std::size_t count,
	bool emptyFirstKey)
{
	std::size_t position = NodeHeaderBytes;
	std::size_t start = from;
	if (emptyFirstKey) {
		const EntryView first = ReadEntry(image, from);
		const EntryInput sentinel {std::span<const uint8> {}, first.value};
		position += WriteEntryAt(node, position, sentinel);
		start = from + first.length;
	}
	std::ranges::copy(image.subspan(start, to - start), node.subspan(position).begin());
	position += to - start;
	SetNodeHeader(node, count, position);
}


// Writes a node image as the node of the tree, or as two nodes when it does not fit. first and second are the frames to reuse, and they
// are optional: a reused frame is one the batch already owns, which saves a copy. A candidate that the result does not use is discarded if
// it is dirty. The caller must have released its pins on the candidates.
inline Result<Replacement> WriteImage(
	TreeContext& context,
	std::span<const uint8> image,
	uint8 level,
	const std::optional<PageReference>& first,
	const std::optional<PageReference>& second)
{
	const std::size_t used = NodeUsedBytes(image);
	Replacement result;
	if (used <= context.nodeCapacity) {
		Result<FrameIndex> target = TargetFor(context, first, level);
		if (!target) {
			return target.Error();
		}
		std::ranges::copy(image.first(used), context.cache.Payload(*target).begin());
		if (second && second->pending) {
			context.cache.Discard(second->frame);
		}
		result.first = PendingAt(*target);
		return result;
	}

	const std::optional<SplitCut> cut = ChooseCut(image, context.nodeCapacity);
	if (!cut) {
		return ResultStatus::dataCorrupted;
	}
	const EntryView separatorEntry = ReadEntry(image, cut->offset);
	std::ranges::copy(separatorEntry.key, context.separator.begin());
	result.split = true;
	result.separatorLength = separatorEntry.key.size();

	Result<FrameIndex> leftTarget = TargetFor(context, first, level);
	if (!leftTarget) {
		return leftTarget.Error();
	}
	Result<FrameIndex> rightTarget = TargetFor(context, second, level);
	if (!rightTarget) {
		return rightTarget.Error();
	}
	const bool internal = level > 0;
	WriteRange(context.cache.Payload(*leftTarget), image, NodeHeaderBytes, cut->offset, cut->entryCount, false);
	WriteRange(
		context.cache.Payload(*rightTarget),
		image,
		cut->offset,
		used,
		NodeCount(image) - cut->entryCount,
		internal);
	result.first = PendingAt(*leftTarget);
	result.second = PendingAt(*rightTarget);
	return result;
}


inline Result<Replacement> InsertInto(
	TreeContext& context,
	const PageReference& node,
	std::optional<uint8> expectedLevel,
	bool mayBePending,
	std::span<const uint8> key,
	std::span<const uint8> value,
	bool replaceExisting)
{
	Result<FrameIndex> frame = AcquireNode(context, node, expectedLevel, mayBePending);
	if (!frame) {
		return frame.Error();
	}
	const uint8 level = context.cache.State(*frame).level;
	const std::span<const uint8> payload = context.cache.Payload(*frame);

	if (level == 0) {
		const std::size_t position = LowerBound(payload, key, false);
		const bool found = position < NodeCount(payload)
			&& std::ranges::equal(ReadEntry(payload, EntryOffset(payload, position)).key, key);
		if (found && !replaceExisting) {
			Release(context, *frame);
			return ResultStatus::duplicateKey;
		}
		const std::array<EntryInput, 1> entry {EntryInput {key, value}};
		const std::size_t removeCount = found ? 1U : 0U;
		ComposeNode(context.staging, payload, position, removeCount, entry);
		Release(context, *frame);
		return WriteImage(context, context.staging, level, node, std::nullopt);
	}

	const std::size_t index = ChildIndex(payload, key);
	const EntryView childEntry = ReadEntry(payload, EntryOffset(payload, index));
	const PageReference child = ReadReference(childEntry.value);
	const bool parentDirty = context.cache.State(*frame).dirty;
	const uint8 childLevel = static_cast<uint8>(level - 1);
	Result<Replacement> below = InsertInto(context, child, childLevel, parentDirty, key, value, replaceExisting);
	if (!below) {
		Release(context, *frame);
		return below.Error();
	}

	std::array<uint8, ReferenceBytes> firstBytes {};
	WriteReference(firstBytes, below->first);
	std::array<uint8, ReferenceBytes> secondBytes {};
	WriteReference(secondBytes, below->second);
	const std::array<EntryInput, 2> replacement {
		EntryInput {childEntry.key, firstBytes},
		EntryInput {context.separator.first(below->separatorLength), secondBytes},
	};
	const std::size_t replacementCount = below->split ? 2U : 1U;
	ComposeNode(context.staging, payload, index, 1, std::span<const EntryInput>(replacement).first(replacementCount));
	Release(context, *frame);
	return WriteImage(context, context.staging, level, node, std::nullopt);
}


inline Result<Replacement> RemoveFrom(
	TreeContext& context,
	const PageReference& node,
	std::optional<uint8> expectedLevel,
	bool mayBePending,
	std::span<const uint8> key,
	bool isRoot)
{
	Result<FrameIndex> frame = AcquireNode(context, node, expectedLevel, mayBePending);
	if (!frame) {
		return frame.Error();
	}
	const uint8 level = context.cache.State(*frame).level;
	const std::span<const uint8> payload = context.cache.Payload(*frame);

	if (level == 0) {
		const std::size_t position = LowerBound(payload, key, false);
		const bool found = position < NodeCount(payload)
			&& std::ranges::equal(ReadEntry(payload, EntryOffset(payload, position)).key, key);
		if (!found) {
			Release(context, *frame);
			return Replacement {};
		}
		ComposeNode(context.staging, payload, position, 1, std::span<const EntryInput> {});
		const bool underflow = !isRoot && NodeUsedBytes(context.staging) < context.nodeCapacity / 2;
		Release(context, *frame);
		Result<Replacement> written = WriteImage(context, context.staging, level, node, std::nullopt);
		if (!written) {
			return written.Error();
		}
		written->removed = true;
		written->underflow = underflow;
		return written;
	}

	const std::size_t count = NodeCount(payload);
	const std::size_t index = ChildIndex(payload, key);
	const EntryView childEntry = ReadEntry(payload, EntryOffset(payload, index));
	const PageReference child = ReadReference(childEntry.value);
	const bool parentDirty = context.cache.State(*frame).dirty;
	const uint8 childLevel = static_cast<uint8>(level - 1);
	Result<Replacement> below = RemoveFrom(context, child, childLevel, parentDirty, key, false);
	if (!below) {
		Release(context, *frame);
		return below.Error();
	}
	if (!below->removed) {
		Release(context, *frame);
		return Replacement {};
	}

	std::array<uint8, ReferenceBytes> firstBytes {};
	std::array<uint8, ReferenceBytes> secondBytes {};
	std::array<EntryInput, 2> replacement {};
	std::size_t replacementCount = 1;
	std::size_t firstReplaced = index;
	std::size_t replacedCount = 1;

	if (below->underflow && count >= 2) {
		// Rebalance the under-full child with a neighbour: merge both into one node when they fit, else split the pair evenly. Either way
		// the parent's two entries are replaced.
		const std::size_t siblingIndex = index + 1 < count ? index + 1 : index - 1;
		const std::size_t leftIndex = std::min(index, siblingIndex);
		const PageReference sibling = ReadReference(ReadEntry(payload, EntryOffset(payload, siblingIndex)).value);
		const bool childIsLeft = index == leftIndex;
		const PageReference leftNode = childIsLeft ? below->first : sibling;
		const PageReference rightNode = childIsLeft ? sibling : below->first;
		const EntryView leftEntry = ReadEntry(payload, EntryOffset(payload, leftIndex));
		const EntryView rightEntry = ReadEntry(payload, leftEntry.offset + leftEntry.length);

		// The child's new node is a batch frame. The sibling came from this node, so it may be pending only if this node is a batch frame
		// too.
		Result<FrameIndex> leftFrame = AcquireNode(context, leftNode, childLevel, childIsLeft || parentDirty);
		if (!leftFrame) {
			Release(context, *frame);
			return leftFrame.Error();
		}
		Result<FrameIndex> rightFrame = AcquireNode(context, rightNode, childLevel, !childIsLeft || parentDirty);
		if (!rightFrame) {
			Release(context, *leftFrame);
			Release(context, *frame);
			return rightFrame.Error();
		}
		ComposeSiblings(
			context.staging,
			context.cache.Payload(*leftFrame),
			context.cache.Payload(*rightFrame),
			rightEntry.key,
			childLevel > 0);
		Release(context, *leftFrame);
		Release(context, *rightFrame);

		Result<Replacement> rebuilt = WriteImage(context, context.staging, childLevel, leftNode, rightNode);
		if (!rebuilt) {
			Release(context, *frame);
			return rebuilt.Error();
		}
		WriteReference(firstBytes, rebuilt->first);
		replacement[0] = EntryInput {leftEntry.key, firstBytes};
		if (rebuilt->split) {
			WriteReference(secondBytes, rebuilt->second);
			replacement[1] = EntryInput {context.separator.first(rebuilt->separatorLength), secondBytes};
			replacementCount = 2;
		}
		firstReplaced = leftIndex;
		replacedCount = 2;
	} else {
		WriteReference(firstBytes, below->first);
		replacement[0] = EntryInput {childEntry.key, firstBytes};
	}

	ComposeNode(
		context.staging,
		payload,
		firstReplaced,
		replacedCount,
		std::span<const EntryInput>(replacement).first(replacementCount));
	const bool underflow = !isRoot && NodeUsedBytes(context.staging) < context.nodeCapacity / 2;
	Release(context, *frame);
	Result<Replacement> written = WriteImage(context, context.staging, level, node, std::nullopt);
	if (!written) {
		return written.Error();
	}
	written->removed = true;
	written->underflow = underflow;
	return written;
}


inline Result<std::optional<RowLengths>> FindFrom(
	TreeContext& context,
	const PageReference& node,
	std::optional<uint8> expectedLevel,
	bool mayBePending,
	std::span<const uint8> startKey,
	bool strict,
	std::span<uint8> keyOut,
	std::span<uint8> valueOut)
{
	Result<FrameIndex> frame = AcquireNode(context, node, expectedLevel, mayBePending);
	if (!frame) {
		return frame.Error();
	}
	const uint8 level = context.cache.State(*frame).level;
	const std::span<const uint8> payload = context.cache.Payload(*frame);

	if (level == 0) {
		const std::size_t position = LowerBound(payload, startKey, strict);
		if (position >= NodeCount(payload)) {
			Release(context, *frame);
			return std::optional<RowLengths> {};
		}
		const EntryView entry = ReadEntry(payload, EntryOffset(payload, position));
		if (keyOut.size() < entry.key.size() || valueOut.size() < entry.value.size()) {
			Release(context, *frame);
			return ResultStatus::invalidArgument;
		}
		std::ranges::copy(entry.key, keyOut.begin());
		std::ranges::copy(entry.value, valueOut.begin());
		RowLengths lengths;
		lengths.keyLength = entry.key.size();
		lengths.valueLength = entry.value.size();
		Release(context, *frame);
		return std::optional<RowLengths>(lengths);
	}

	// A child can hold no row at or after the key (after its last row, or it is empty), so the next children are tried in turn. Every row
	// of a later child is above the key, so the first row of that child is the answer there.
	const std::size_t count = NodeCount(payload);
	const bool parentDirty = context.cache.State(*frame).dirty;
	const uint8 childLevel = static_cast<uint8>(level - 1);
	for (std::size_t index = ChildIndex(payload, startKey); index < count; index++) {
		const PageReference child = ReadReference(ReadEntry(payload, EntryOffset(payload, index)).value);
		Result<std::optional<RowLengths>> found = FindFrom(
			context,
			child,
			childLevel,
			parentDirty,
			startKey,
			strict,
			keyOut,
			valueOut);
		if (!found || found->has_value()) {
			Release(context, *frame);
			return found;
		}
	}
	Release(context, *frame);
	return std::optional<RowLengths> {};
}


}  // namespace Detail


// Number of levels of the tree: one for a tree that is a single leaf.
inline Result<std::size_t> LevelCount(TreeContext context, const PageReference& root) {
	Result<uint8> level = Detail::LevelOf(context, root);
	if (!level) {
		return level.Error();
	}
	return static_cast<std::size_t>(*level) + 1;
}


// A tree with one empty leaf, dirty.
inline Result<PageReference> CreateEmptyTree(TreeContext context) {
	Result<FrameIndex> frame = context.cache.CreateDirty(0, context.objectId);
	if (!frame) {
		return frame.Error();
	}
	InitializeNode(context.cache.Payload(*frame));
	return Detail::PendingAt(*frame);
}


// Copies the value of key into valueOut and returns its length. notFound when the key is absent.
inline Result<std::size_t> Lookup(
	TreeContext context,
	const PageReference& root,
	std::span<const uint8> key,
	std::span<uint8> valueOut)
{
	PageReference node = root;
	std::optional<uint8> expectedLevel;
	bool mayBePending = true;
	while (true) {
		Result<FrameIndex> frame = Detail::AcquireNode(context, node, expectedLevel, mayBePending);
		if (!frame) {
			return frame.Error();
		}
		const std::span<const uint8> payload = context.cache.Payload(*frame);
		const uint8 level = context.cache.State(*frame).level;
		if (level > 0) {
			const PageReference child = ReadReference(ReadEntry(payload, EntryOffset(payload, ChildIndex(payload, key))).value);
			mayBePending = context.cache.State(*frame).dirty;
			expectedLevel = static_cast<uint8>(level - 1);
			Detail::Release(context, *frame);
			node = child;
			continue;
		}

		const std::size_t position = LowerBound(payload, key, false);
		if (position >= NodeCount(payload)) {
			Detail::Release(context, *frame);
			return ResultStatus::notFound;
		}
		const EntryView entry = ReadEntry(payload, EntryOffset(payload, position));
		if (!std::ranges::equal(entry.key, key)) {
			Detail::Release(context, *frame);
			return ResultStatus::notFound;
		}
		if (valueOut.size() < entry.value.size()) {
			Detail::Release(context, *frame);
			return ResultStatus::invalidArgument;
		}
		std::ranges::copy(entry.value, valueOut.begin());
		const std::size_t length = entry.value.size();
		Detail::Release(context, *frame);
		return length;
	}
}


// Inserts key, or replaces its value when replaceExisting is set. Without it an existing key fails with duplicateKey. Returns the new root.
// The tree's old pages stay valid for readers of the old root.
inline Result<PageReference> Insert(
	TreeContext context,
	const PageReference& root,
	std::span<const uint8> key,
	std::span<const uint8> value,
	bool replaceExisting)
{
	if (key.size() > context.maximumKeyBytes || value.size() > context.maximumInlineValueBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<uint8> rootLevel = Detail::LevelOf(context, root);
	if (!rootLevel) {
		return rootLevel.Error();
	}
	Result<Detail::Replacement> change = Detail::InsertInto(context, root, std::nullopt, true, key, value, replaceExisting);
	if (!change) {
		return change.Error();
	}
	if (!change->split) {
		return change->first;
	}

	// The root itself split: a new root above the two halves. Its first key is the empty sentinel.
	std::array<uint8, ReferenceBytes> firstBytes {};
	WriteReference(firstBytes, change->first);
	std::array<uint8, ReferenceBytes> secondBytes {};
	WriteReference(secondBytes, change->second);
	const std::array<EntryInput, 2> entries {
		EntryInput {std::span<const uint8> {}, firstBytes},
		EntryInput {context.separator.first(change->separatorLength), secondBytes},
	};
	BuildNode(context.staging, entries);
	Result<Detail::Replacement> newRoot = Detail::WriteImage(
		context,
		context.staging,
		static_cast<uint8>(*rootLevel + 1),
		std::nullopt,
		std::nullopt);
	if (!newRoot) {
		return newRoot.Error();
	}
	return newRoot->first;
}


inline Result<RemoveOutcome> Remove(TreeContext context, const PageReference& root, std::span<const uint8> key) {
	if (key.size() > context.maximumKeyBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<Detail::Replacement> change = Detail::RemoveFrom(context, root, std::nullopt, true, key, true);
	if (!change) {
		return change.Error();
	}
	RemoveOutcome outcome;
	if (!change->removed) {
		outcome.root = root;
		return outcome;
	}

	// An internal root with one child is replaced by that child, so the tree gets no taller than its rows need. The first node is the
	// batch's own frame; every later node is read from a node that is checked as it is pinned.
	PageReference current = change->first;
	std::optional<uint8> expectedLevel;
	bool mayBePending = true;
	while (true) {
		Result<FrameIndex> frame = Detail::AcquireNode(context, current, expectedLevel, mayBePending);
		if (!frame) {
			return frame.Error();
		}
		const std::span<const uint8> payload = context.cache.Payload(*frame);
		const uint8 level = context.cache.State(*frame).level;
		const bool dirtyNode = context.cache.State(*frame).dirty;
		const bool collapses = level > 0 && NodeCount(payload) == 1;
		const PageReference onlyChild = collapses
			? ReadReference(ReadEntry(payload, NodeHeaderBytes).value)
			: PageReference {};
		Detail::Release(context, *frame);
		if (!collapses) {
			break;
		}
		if (current.pending) {
			context.cache.Discard(current.frame);
		}
		current = onlyChild;
		expectedLevel = static_cast<uint8>(level - 1);
		mayBePending = dirtyNode;
	}
	outcome.root = current;
	outcome.removed = true;
	return outcome;
}


// The first row whose key is not below startKey (above it when strict). Its key and value are copied into keyOut and valueOut. Returns
// nothing when no such row exists.
inline Result<std::optional<RowLengths>> FindAtLeast(
	TreeContext context,
	const PageReference& root,
	std::span<const uint8> startKey,
	bool strict,
	std::span<uint8> keyOut,
	std::span<uint8> valueOut)
{
	return Detail::FindFrom(context, root, std::nullopt, true, startKey, strict, keyOut, valueOut);
}


}  // namespace EBDB::BTree
