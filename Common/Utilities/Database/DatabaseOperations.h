#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Database/BTree/Node.h>
#include <Utilities/Database/BTree/PageCache.h>
#include <Utilities/Database/BTree/Tree.h>
#include <Utilities/Database/Config.h>
#include <Utilities/Database/DatabaseCore.h>
#include <Utilities/Database/Storage/Format.h>
#include <Utilities/Database/Storage/SegmentStore.h>
#include <Utilities/Database/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>


// The operations of the database on its core: layout of the arena, the catalog, the write and read paths of a batch, and the commit.
// Database.h is the public face; this file is the engine behind it.


namespace EBDB::Detail {


using BTree::FrameIndex;
using BTree::FrameState;
using BTree::PageReference;
using BTree::ReferenceBytes;


// Regions of the arena start on this boundary, and so does the arena itself.
inline constexpr std::size_t ArenaAlignment = 16;

// The batch needs room for a path and a catalog update at once, which a few frames do not give.
inline constexpr std::size_t MinimumFrameCount = 16;

// Tree ids are the catalog keys, as big-endian integers so that the catalog orders them by id.
inline constexpr std::size_t CatalogKeyBytes = 4;
inline constexpr std::size_t CatalogValueHeaderBytes = 2;
inline constexpr std::size_t MaximumTreeNameBytes = 64;
inline constexpr uint32 CatalogObjectId = 0U;

// The root payload of every commit: the catalog root (12 bytes), the usage-table root that step 3 adds (12 bytes, zero until then), the
// next tree id (4 bytes) and four reserved bytes.
inline constexpr std::size_t RootPayloadBytes = 32;
inline constexpr std::size_t RootNextTreeIdOffset = 24;


struct Layout {
	std::size_t coreOffset = 0;
	std::size_t storeOffset = 0;
	std::size_t storeBytes = 0;
	std::size_t frameStateOffset = 0;
	std::size_t payloadOffset = 0;
	std::size_t framePayloadBytes = 0;
	std::size_t stagingOffset = 0;
	std::size_t stagingBytes = 0;
	std::size_t separatorOffset = 0;
	std::size_t lookupOffset = 0;
	std::size_t entryOffset = 0;
	std::size_t pageInputOffset = 0;
	std::size_t totalBytes = 0;
};


struct CatalogEntry {
	TreeKind kind = TreeKind::ordered;
	std::span<const uint8> name {};
	PageReference root {};
};


inline std::size_t AlignUp(std::size_t value) {
	return (value + ArenaAlignment - 1) / ArenaAlignment * ArenaAlignment;
}


// Reserves bytes at the next aligned position of the arena and returns that position.
inline std::size_t Reserve(std::size_t& cursor, std::size_t bytes) {
	cursor = AlignUp(cursor);
	const std::size_t start = cursor;
	cursor += bytes;
	return start;
}


inline std::optional<Layout> LayoutFor(const Config& config) {
	const std::size_t storeBytes = SegmentStore::RequiredArenaBytes(config.segmentStore);
	if (storeBytes == 0) {
		return std::nullopt;
	}
	const std::size_t pageBytes = config.segmentStore.pageSize;
	const std::size_t payloadBytes = pageBytes - Storage::PageHeaderBytes;
	const std::size_t frames = config.frameCount;
	const std::size_t keyBytes = config.maximumKeyBytes;
	const std::size_t valueBytes = config.maximumInlineValueBytes;

	if (frames < MinimumFrameCount || keyBytes < CatalogKeyBytes) {
		return std::nullopt;
	}
	if (valueBytes < CatalogValueHeaderBytes + MaximumTreeNameBytes + ReferenceBytes) {
		return std::nullopt;
	}
	// Two of the largest entries must fit one node, so that every split and every merge has a valid cut.
	const std::size_t largestEntry = BTree::EntryHeaderBytes + keyBytes + std::max(valueBytes, ReferenceBytes);
	if (payloadBytes < BTree::NodeHeaderBytes + 2 * largestEntry) {
		return std::nullopt;
	}
	// A batch may hold every frame dirty, and its commit must then fit one segment together with its record.
	const std::size_t slots = config.segmentStore.segmentSize / pageBytes - 1;
	const std::size_t recordBytes = Storage::CommitRecordHeaderBytes
		+ Storage::CommitRecordChecksumEntryBytes * frames
		+ RootPayloadBytes;
	const std::size_t recordSlots = (recordBytes + pageBytes - 1) / pageBytes;
	if (slots < frames + recordSlots) {
		return std::nullopt;
	}

	Layout layout;
	layout.storeBytes = storeBytes;
	layout.framePayloadBytes = payloadBytes;
	layout.stagingBytes = 2 * payloadBytes + keyBytes + BTree::NodeHeaderBytes;

	std::size_t cursor = 0;
	layout.coreOffset = Reserve(cursor, sizeof(DatabaseCore));
	layout.storeOffset = Reserve(cursor, storeBytes);
	layout.frameStateOffset = Reserve(cursor, frames * sizeof(FrameState));
	layout.payloadOffset = Reserve(cursor, frames * payloadBytes);
	layout.stagingOffset = Reserve(cursor, layout.stagingBytes);
	layout.separatorOffset = Reserve(cursor, keyBytes);
	layout.lookupOffset = Reserve(cursor, valueBytes);
	layout.entryOffset = Reserve(cursor, valueBytes);
	layout.pageInputOffset = Reserve(cursor, frames * sizeof(PageInput));
	layout.totalBytes = AlignUp(cursor);
	return layout;
}


inline bool CatalogRowIsCommitted(std::span<const uint8> key, std::span<const uint8> value);


// Places the state of a database in the arena: the frame bookkeeping, the page inputs and the core itself.
inline DatabaseCore* PlaceCore(std::span<uint8> arena, const Layout& layout, const Config& config, SegmentStore&& store) {
	const std::size_t frames = config.frameCount;
	std::span<FrameState> frameStates(
		reinterpret_cast<FrameState*>(arena.data() + layout.frameStateOffset),
		frames);
	for (FrameState& state : frameStates) {
		std::construct_at(std::addressof(state));
	}
	std::span<PageInput> pageInputs(reinterpret_cast<PageInput*>(arena.data() + layout.pageInputOffset), frames);
	for (PageInput& input : pageInputs) {
		std::construct_at(std::addressof(input));
	}

	BTree::PageCache cache(
		frameStates,
		arena.subspan(layout.payloadOffset, frames * layout.framePayloadBytes),
		layout.framePayloadBytes);
	return std::construct_at(
		reinterpret_cast<DatabaseCore*>(arena.data() + layout.coreOffset),
		DatabaseCore {
			.config = config,
			.store = std::move(store),
			.cache = std::move(cache),
			.staging = arena.subspan(layout.stagingOffset, layout.stagingBytes),
			.separator = arena.subspan(layout.separatorOffset, config.maximumKeyBytes),
			.lookupValue = arena.subspan(layout.lookupOffset, config.maximumInlineValueBytes),
			.entryValue = arena.subspan(layout.entryOffset, config.maximumInlineValueBytes),
			.pageInputs = pageInputs,
		});
}


inline BTree::TreeContext ContextFor(DatabaseCore& core, uint32 objectId) {
	return BTree::TreeContext {
		.store = core.store,
		.cache = core.cache,
		.staging = core.staging,
		.separator = core.separator,
		.objectId = objectId,
		.nodeCapacity = core.config.segmentStore.pageSize - Storage::PageHeaderBytes,
		.maximumKeyBytes = core.config.maximumKeyBytes,
		.maximumInlineValueBytes = core.config.maximumInlineValueBytes,
		.leafValueIsValid = objectId == CatalogObjectId ? &CatalogRowIsCommitted : nullptr,
	};
}


inline std::array<uint8, CatalogKeyBytes> CatalogKeyOf(TreeId tree) {
	std::array<uint8, CatalogKeyBytes> key {};
	ByteConverter::Put<uint32, ByteOrder::big>(key, 0, tree);
	return key;
}


inline TreeId TreeIdOf(std::span<const uint8> key) {
	return ByteConverter::Get<uint32, ByteOrder::big>(key, 0);
}


inline std::span<const uint8> NameBytes(std::string_view name) {
	return std::span<const uint8>(reinterpret_cast<const uint8*>(name.data()), name.size());
}


// Catalog value: kind (1 byte), name length (1), name, root reference (12).
inline std::size_t EncodeCatalogEntry(
	std::span<uint8> value,
	TreeKind kind,
	std::span<const uint8> name,
	const PageReference& root)
{
	value[0] = static_cast<uint8>(kind);
	value[1] = static_cast<uint8>(name.size());
	std::ranges::copy(name, value.subspan(CatalogValueHeaderBytes).begin());
	BTree::WriteReference(value.subspan(CatalogValueHeaderBytes + name.size(), ReferenceBytes), root);
	return CatalogValueHeaderBytes + name.size() + ReferenceBytes;
}


inline std::optional<CatalogEntry> DecodeCatalogEntry(std::span<const uint8> value) {
	if (value.size() < CatalogValueHeaderBytes) {
		return std::nullopt;
	}
	const std::size_t nameLength = value[1];
	if (nameLength == 0 || nameLength > MaximumTreeNameBytes) {
		return std::nullopt;
	}
	if (value.size() != CatalogValueHeaderBytes + nameLength + ReferenceBytes) {
		return std::nullopt;
	}
	const auto kind = static_cast<TreeKind>(value[0]);
	if (kind != TreeKind::ordered) {
		return std::nullopt;
	}
	CatalogEntry entry;
	entry.kind = kind;
	entry.name = value.subspan(CatalogValueHeaderBytes, nameLength);
	entry.root = BTree::ReadReference(value.subspan(CatalogValueHeaderBytes + nameLength, ReferenceBytes));
	return entry;
}


// Address a reference of the batch takes once the commit assigns addresses. Pending references are dirty frames: the frame's batch
// position gives its page slot after the first slot of the commit. A pending reference that names a frame which is not a dirty frame of
// this batch is corrupted, not a frame to index.
inline Result<PageReference> Resolved(std::span<const FrameState> frames, PageAddress first, const PageReference& reference) {
	if (!reference.pending) {
		return reference;
	}
	if (reference.frame >= frames.size() || !frames[reference.frame].dirty) {
		return ResultStatus::dataCorrupted;
	}
	PageReference resolved;
	resolved.address = PageAddress {first.segmentSequence, first.slot + frames[reference.frame].batchPosition};
	return resolved;
}


// Replaces the pending reference stored at offset with the address it resolves to.
inline ResultStatus RewriteReference(
	std::span<uint8> payload,
	std::size_t offset,
	std::span<const FrameState> frames,
	PageAddress first)
{
	const std::span<uint8> value = payload.subspan(offset, ReferenceBytes);
	const PageReference reference = BTree::ReadReference(value);
	if (reference.pending) {
		Result<PageReference> resolved = Resolved(frames, first, reference);
		if (!resolved) {
			return resolved.Error();
		}
		BTree::WriteReference(value, *resolved);
	}
	return ResultStatus::ok;
}


// Rewrites the pending references of a dirty page before it is written. Internal nodes hold child references in their values. Catalog
// leaves hold the root of each tree in the value, after the name. Each catalog value must decode first: its name length is what locates
// the root.
inline ResultStatus ResolveNodeReferences(
	std::span<uint8> payload,
	const FrameState& state,
	std::span<const FrameState> frames,
	PageAddress first)
{
	const std::span<const uint8> view = payload;
	const std::size_t count = BTree::NodeCount(view);
	std::size_t offset = BTree::NodeHeaderBytes;
	for (std::size_t index = 0; index < count; index++) {
		const BTree::EntryView entry = BTree::ReadEntry(view, offset);
		const std::size_t valueOffset = entry.offset + BTree::EntryHeaderBytes + entry.key.size();
		if (state.level > 0) {
			ResultStatus rewritten = RewriteReference(payload, valueOffset, frames, first);
			if (rewritten != ResultStatus::ok) {
				return rewritten;
			}
		} else if (state.objectId == CatalogObjectId) {
			if (!DecodeCatalogEntry(entry.value)) {
				return ResultStatus::dataCorrupted;
			}
			const std::size_t nameLength = entry.value[1];
			ResultStatus rewritten = RewriteReference(
				payload,
				valueOffset + CatalogValueHeaderBytes + nameLength,
				frames,
				first);
			if (rewritten != ResultStatus::ok) {
				return rewritten;
			}
		}
		offset += entry.length;
	}
	return ResultStatus::ok;
}


// A committed catalog row must have a tree-id key of its size, and a value that decodes to a committed root: a pending root names a frame
// of the batch that wrote it, which a committed page cannot do. Applied to committed catalog leaves when they are pinned, before any of
// their rows is read.
inline bool CatalogRowIsCommitted(std::span<const uint8> key, std::span<const uint8> value) {
	if (key.size() != CatalogKeyBytes) {
		return false;
	}
	const std::optional<CatalogEntry> entry = DecodeCatalogEntry(value);
	return entry && !entry->root.pending;
}


inline ResultStatus CheckWritable(const DatabaseCore& core) {
	if (!core.usable) {
		return ResultStatus::ioError;
	}
	if (!core.batchOpen) {
		return ResultStatus::invalidArgument;
	}
	return ResultStatus::ok;
}


// Checks that the next step fits the cache: dirtyFrames new dirty frames and pinnedFrames pinned ones, beside the dirty frames already
// held. A shortage returns outOfMemory before the step changes anything.
inline ResultStatus Admit(const DatabaseCore& core, std::size_t dirtyFrames, std::size_t pinnedFrames) {
	if (!core.cache.HasRoom(dirtyFrames, pinnedFrames)) {
		return ResultStatus::outOfMemory;
	}
	return ResultStatus::ok;
}


// A change to a tree and the catalog update that follows it. Each walks its tree once: a path copy of 2 frames per level plus one for a
// split at the root, and the same again for the catalog.
inline ResultStatus AdmitMutation(const DatabaseCore& core, std::size_t treeLevels, std::size_t catalogLevels) {
	const std::size_t dirty = 2 * (treeLevels + catalogLevels) + 2;
	const std::size_t pinned = std::max(treeLevels, catalogLevels) + 1;
	return Admit(core, dirty, pinned);
}


inline Result<CatalogEntry> LookUpEntryAt(DatabaseCore& core, const PageReference& catalogRoot, TreeId tree) {
	const std::array<uint8, CatalogKeyBytes> key = CatalogKeyOf(tree);
	Result<std::size_t> length = BTree::Lookup(ContextFor(core, CatalogObjectId), catalogRoot, key, core.lookupValue);
	if (!length) {
		return length.Error();
	}
	const std::optional<CatalogEntry> entry = DecodeCatalogEntry(core.lookupValue.first(*length));
	if (!entry) {
		return ResultStatus::dataCorrupted;
	}
	return *entry;
}


// The entry as the batch sees it.
inline Result<CatalogEntry> LookUpEntry(DatabaseCore& core, TreeId tree) {
	return LookUpEntryAt(core, core.catalogRoot, tree);
}


// Stores the catalog entry of a tree with the given root. The name must not alias entryValue.
inline ResultStatus StoreCatalogEntry(
	DatabaseCore& core,
	TreeId tree,
	TreeKind kind,
	std::span<const uint8> name,
	const PageReference& root,
	bool replaceExisting)
{
	const std::size_t length = EncodeCatalogEntry(core.entryValue, kind, name, root);
	const std::array<uint8, CatalogKeyBytes> key = CatalogKeyOf(tree);
	Result<PageReference> newRoot = BTree::Insert(
		ContextFor(core, CatalogObjectId),
		core.catalogRoot,
		key,
		core.entryValue.first(length),
		replaceExisting);
	if (!newRoot) {
		return newRoot.Error();
	}
	core.catalogRoot = *newRoot;
	return ResultStatus::ok;
}


// The tree with the given name in the catalog at catalogRoot, if there is one.
inline Result<std::optional<TreeId>> FindTreeByNameAt(DatabaseCore& core, const PageReference& catalogRoot, std::string_view name) {
	std::array<uint8, CatalogKeyBytes> position {};
	std::span<const uint8> startKey {};
	bool strict = false;
	while (true) {
		Result<std::optional<BTree::RowLengths>> row = BTree::FindAtLeast(
			ContextFor(core, CatalogObjectId),
			catalogRoot,
			startKey,
			strict,
			core.separator,
			core.lookupValue);
		if (!row) {
			return row.Error();
		}
		if (!row->has_value()) {
			return std::optional<TreeId> {};
		}
		const BTree::RowLengths& lengths = **row;
		const std::optional<CatalogEntry> entry = DecodeCatalogEntry(core.lookupValue.first(lengths.valueLength));
		if (!entry) {
			return ResultStatus::dataCorrupted;
		}
		if (std::ranges::equal(entry->name, NameBytes(name))) {
			return std::optional<TreeId>(TreeIdOf(core.separator.first(lengths.keyLength)));
		}
		std::ranges::copy(core.separator.first(lengths.keyLength), position.begin());
		startKey = position;
		strict = true;
	}
}


// The tree with the given name in the batch's catalog, if there is one.
inline Result<std::optional<TreeId>> FindTreeByName(DatabaseCore& core, std::string_view name) {
	return FindTreeByNameAt(core, core.catalogRoot, name);
}


// Adds (or, when replaceExisting, sets) a row, and points the catalog at the tree's new root when the root changed.
inline ResultStatus WriteRow(
	DatabaseCore& core,
	TreeId tree,
	std::span<const uint8> key,
	std::span<const uint8> value,
	bool replaceExisting)
{
	ResultStatus writable = CheckWritable(core);
	if (writable != ResultStatus::ok) {
		return writable;
	}
	if (key.size() > core.config.maximumKeyBytes || value.size() > core.config.maximumInlineValueBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<CatalogEntry> entry = LookUpEntry(core, tree);
	if (!entry) {
		return entry.Error();
	}
	Result<std::size_t> treeLevels = BTree::LevelCount(ContextFor(core, tree), entry->root);
	if (!treeLevels) {
		return treeLevels.Error();
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	ResultStatus admitted = AdmitMutation(core, *treeLevels, *catalogLevels);
	if (admitted != ResultStatus::ok) {
		return admitted;
	}

	Result<PageReference> newRoot = BTree::Insert(ContextFor(core, tree), entry->root, key, value, replaceExisting);
	if (!newRoot) {
		return newRoot.Error();
	}
	if (*newRoot == entry->root) {
		return ResultStatus::ok;
	}
	return StoreCatalogEntry(core, tree, entry->kind, entry->name, *newRoot, true);
}


inline Result<bool> RemoveRow(DatabaseCore& core, TreeId tree, std::span<const uint8> key) {
	ResultStatus writable = CheckWritable(core);
	if (writable != ResultStatus::ok) {
		return writable;
	}
	if (key.size() > core.config.maximumKeyBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<CatalogEntry> entry = LookUpEntry(core, tree);
	if (!entry) {
		return entry.Error();
	}
	Result<std::size_t> treeLevels = BTree::LevelCount(ContextFor(core, tree), entry->root);
	if (!treeLevels) {
		return treeLevels.Error();
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	ResultStatus admitted = AdmitMutation(core, *treeLevels, *catalogLevels);
	if (admitted != ResultStatus::ok) {
		return admitted;
	}

	Result<BTree::RemoveOutcome> outcome = BTree::Remove(ContextFor(core, tree), entry->root, key);
	if (!outcome) {
		return outcome.Error();
	}
	if (!outcome->removed) {
		return false;
	}
	if (!(outcome->root == entry->root)) {
		ResultStatus stored = StoreCatalogEntry(core, tree, entry->kind, entry->name, outcome->root, true);
		if (stored != ResultStatus::ok) {
			return stored;
		}
	}
	return true;
}


inline Result<TreeId> CreateTreeIn(DatabaseCore& core, std::string_view name, TreeKind kind) {
	ResultStatus writable = CheckWritable(core);
	if (writable != ResultStatus::ok) {
		return writable;
	}
	if (name.empty() || name.size() > MaximumTreeNameBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<std::optional<TreeId>> existing = FindTreeByName(core, name);
	if (!existing) {
		return existing.Error();
	}
	if (existing->has_value()) {
		// A tree of this name is already in the catalog: the name is not unique.
		return ResultStatus::nameNotUnique;
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	// The new leaf is one dirty frame; the catalog insert is a path of the catalog.
	ResultStatus admitted = Admit(core, 2 * *catalogLevels + 2, *catalogLevels + 1);
	if (admitted != ResultStatus::ok) {
		return admitted;
	}

	const TreeId tree = core.nextTreeId;
	Result<PageReference> leaf = BTree::CreateEmptyTree(ContextFor(core, tree));
	if (!leaf) {
		return leaf.Error();
	}
	ResultStatus stored = StoreCatalogEntry(core, tree, kind, NameBytes(name), *leaf, false);
	if (stored != ResultStatus::ok) {
		return stored;
	}
	core.nextTreeId = tree + 1;
	return tree;
}


// Looks a key up in a tree of the catalog at catalogRoot. The usability and key checks are the caller's.
inline Result<std::size_t> FindValueAt(
	DatabaseCore& core,
	const PageReference& catalogRoot,
	TreeId tree,
	std::span<const uint8> key,
	std::span<uint8> valueOut)
{
	Result<CatalogEntry> entry = LookUpEntryAt(core, catalogRoot, tree);
	if (!entry) {
		return entry.Error();
	}
	return BTree::Lookup(ContextFor(core, tree), entry->root, key, valueOut);
}


// Discards every dirty frame and returns the catalog and the tree-id counter to the committed state.
inline void AbortBatch(DatabaseCore& core) {
	std::span<FrameState> frames = core.cache.Frames();
	for (std::size_t index = 0; index < frames.size(); index++) {
		if (frames[index].dirty) {
			core.cache.Discard(static_cast<FrameIndex>(index));
		}
	}
	core.catalogRoot = core.committedCatalogRoot;
	core.nextTreeId = core.committedNextTreeId;
	core.batchOpen = false;
}


// Publishes the batch: its dirty pages and the root payload go into one commit record. The pages reference each other by address, so
// their addresses are fixed first (from the first slot the store will use) and the pending references are rewritten to them before anything
// is written.
inline Result<CommitReceipt> CommitBatch(DatabaseCore& core) {
	if (!core.usable) {
		return ResultStatus::ioError;
	}
	const uint32 dirtyCount = core.cache.DirtyCount();
	if (dirtyCount == 0) {
		core.batchOpen = false;
		CommitReceipt receipt;
		receipt.sequence = core.store.LastCommitSequence();
		return receipt;
	}

	// Asked before any change, so a batch too large for one segment leaves the batch open and nothing written.
	Result<PageAddress> first = core.store.PredictFirstPageAddress(dirtyCount, RootPayloadBytes);
	if (!first) {
		return first.Error();
	}

	std::span<FrameState> frames = core.cache.Frames();
	uint32 position = 0;
	for (FrameState& state : frames) {
		if (state.dirty) {
			state.batchPosition = position;
			position += 1;
		}
	}
	const std::span<const FrameState> frameView = frames;
	// Fails before anything is written, so a corrupted page leaves the batch open for Abort.
	for (std::size_t index = 0; index < frames.size(); index++) {
		if (frames[index].dirty) {
			ResultStatus resolved = ResolveNodeReferences(
				core.cache.Payload(static_cast<FrameIndex>(index)),
				frames[index],
				frameView,
				*first);
			if (resolved != ResultStatus::ok) {
				return resolved;
			}
		}
	}

	Result<PageReference> catalogAddress = Resolved(frameView, *first, core.catalogRoot);
	if (!catalogAddress) {
		return catalogAddress.Error();
	}
	std::array<uint8, RootPayloadBytes> rootPayload {};
	BTree::WriteReference(std::span<uint8>(rootPayload).first(ReferenceBytes), *catalogAddress);
	ByteConverter::Put<uint32, ByteOrder::little>(rootPayload, RootNextTreeIdOffset, core.nextTreeId);

	for (std::size_t index = 0; index < frames.size(); index++) {
		if (!frames[index].dirty) {
			continue;
		}
		const std::span<const uint8> payload = core.cache.Payload(static_cast<FrameIndex>(index));
		PageInput input;
		input.type = PageType::data;
		input.level = frames[index].level;
		input.objectId = frames[index].objectId;
		input.payload = payload.first(BTree::NodeUsedBytes(payload));
		core.pageInputs[frames[index].batchPosition] = input;
	}

	Result<CommitReceipt> receipt = core.store.Commit(core.pageInputs.first(dirtyCount), rootPayload);
	if (!receipt) {
		core.usable = false;
		return receipt.Error();
	}
	if (receipt->segmentSequence != first->segmentSequence || receipt->firstSlot != first->slot) {
		core.usable = false;
		return ResultStatus::dataCorrupted;
	}

	for (std::size_t index = 0; index < frames.size(); index++) {
		if (frames[index].dirty) {
			const uint32 slot = first->slot + frames[index].batchPosition;
			const FrameIndex frame = static_cast<FrameIndex>(index);
			core.cache.MarkCommitted(
				frame,
				PageAddress {first->segmentSequence, slot},
				receipt->sequence,
				BTree::NodeUsedBytes(core.cache.Payload(frame)));
		}
	}
	core.committedCatalogRoot = *catalogAddress;
	core.catalogRoot = *catalogAddress;
	core.committedNextTreeId = core.nextTreeId;
	core.batchOpen = false;
	return *receipt;
}


}  // namespace EBDB::Detail
