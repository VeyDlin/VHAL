#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Database/EBDB/BTree/PageCache.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <limits>
#include <span>


// Node layout inside a page payload (docs/format.md, "Tree node"): entry count (2 bytes), used bytes (2 bytes, header included), then the
// entries in key order. An entry is key length (2), value length (2), key, value. The node code reads and writes the bytes in place and
// checks what it reads, so a damaged node is refused rather than used.


namespace EBDB::BTree {


// Node layout inside a page payload.
inline constexpr std::size_t NodeHeaderBytes = 4;
inline constexpr std::size_t EntryHeaderBytes = 4;

// A reference in an internal entry's value: segment sequence (8 bytes), then slot (4 bytes).
inline constexpr std::size_t ReferenceBytes = 12;

// Segment sequence that marks a reference to a dirty frame. The slot of such a reference holds the frame index. The commit replaces it
// with the address the commit assigns. No committed page has this sequence.
inline constexpr uint64 PendingSequence = std::numeric_limits<uint64>::max();


// Where a tree page is: a committed page, or a dirty frame that the open batch will commit.
struct PageReference {
	bool pending = false;
	FrameIndex frame = 0;
	PageAddress address {};


	friend bool operator==(const PageReference& left, const PageReference& right) = default;
};


// One key and value to write into a node. The spans may point into another node; they must stay valid for the call. A value with
// overflow set is an overflow descriptor, not the value itself.
struct EntryInput {
	std::span<const uint8> key {};
	std::span<const uint8> value {};
	bool overflow = false;
};


// One encoded entry of a node. The spans point into the node. The value is the descriptor when overflow is set.
struct EntryView {
	std::size_t offset = 0;
	std::size_t length = 0;
	std::span<const uint8> key {};
	std::span<const uint8> value {};
	bool overflow = false;
};


// Checks one row of a leaf for a tree whose rows are structured (the catalog). Returns false when the row is not valid.
using LeafValueCheck = bool (*)(std::span<const uint8> key, std::span<const uint8> value);


// What a committed node is checked against. A leaf value check is optional and applies to leaves only. Overflow descriptors are allowed
// only in trees that allow overflow (the catalog holds none).
struct NodeLimits {
	uint32 objectId = 0;
	std::size_t maximumKeyBytes = 0;
	std::size_t maximumInlineValueBytes = 0;
	std::size_t maximumValueBytes = 0;
	bool allowOverflow = false;
	LeafValueCheck leafValueIsValid = nullptr;
};


// Highest level a tree root may have. Levels fall by one at every step down, so this also bounds how deep any search goes.
inline constexpr uint8 MaximumTreeLevel = 16;

// The high bit of an entry's value length marks a leaf value that is stored in overflow pages. Its value is then the descriptor: the
// reference of the first overflow page (12 bytes) and the total length of the value (4 bytes). Values are bounded far below 32 KiB, so
// the bit never belongs to a length.
inline constexpr uint16 OverflowFlag = 0x8000U;
inline constexpr uint16 ValueLengthMask = 0x7FFFU;
inline constexpr std::size_t OverflowDescriptorBytes = 16;
inline constexpr std::size_t OverflowLengthOffset = 12;


inline constexpr std::size_t CountOffset = 0;
inline constexpr std::size_t UsedOffset = 2;
inline constexpr std::size_t KeyLengthOffset = 0;
inline constexpr std::size_t ValueLengthOffset = 2;
inline constexpr std::size_t ReferenceSlotOffset = 8;


inline std::size_t NodeCount(std::span<const uint8> node) {
	return ByteConverter::Get<uint16, ByteOrder::little>(node, CountOffset);
}


// Bytes in use, the header included. The node's image is exactly this long.
inline std::size_t NodeUsedBytes(std::span<const uint8> node) {
	return ByteConverter::Get<uint16, ByteOrder::little>(node, UsedOffset);
}


inline void SetNodeHeader(std::span<uint8> node, std::size_t count, std::size_t usedBytes) {
	ByteConverter::Put<uint16, ByteOrder::little>(node, CountOffset, static_cast<uint16>(count));
	ByteConverter::Put<uint16, ByteOrder::little>(node, UsedOffset, static_cast<uint16>(usedBytes));
}


// Makes the node empty.
inline void InitializeNode(std::span<uint8> node) {
	SetNodeHeader(node, 0, NodeHeaderBytes);
}


inline EntryView ReadEntry(std::span<const uint8> node, std::size_t offset) {
	const std::size_t keyLength = ByteConverter::Get<uint16, ByteOrder::little>(node, offset + KeyLengthOffset);
	const uint16 rawValueLength = ByteConverter::Get<uint16, ByteOrder::little>(node, offset + ValueLengthOffset);
	const std::size_t valueLength = rawValueLength & ValueLengthMask;

	EntryView view;
	view.offset = offset;
	view.length = EntryHeaderBytes + keyLength + valueLength;
	view.key = node.subspan(offset + EntryHeaderBytes, keyLength);
	view.value = node.subspan(offset + EntryHeaderBytes + keyLength, valueLength);
	view.overflow = (rawValueLength & OverflowFlag) != 0;
	return view;
}


// Offset of the entry with the given index. An index equal to the count gives the used length.
inline std::size_t EntryOffset(std::span<const uint8> node, std::size_t index) {
	std::size_t offset = NodeHeaderBytes;
	for (std::size_t current = 0; current < index; current++) {
		offset += ReadEntry(node, offset).length;
	}
	return offset;
}


// Writes one entry at offset and returns its encoded length.
inline std::size_t WriteEntryAt(std::span<uint8> node, std::size_t offset, const EntryInput& entry) {
	const uint16 flag = entry.overflow ? OverflowFlag : static_cast<uint16>(0);
	ByteConverter::Put<uint16, ByteOrder::little>(node, offset + KeyLengthOffset, static_cast<uint16>(entry.key.size()));
	ByteConverter::Put<uint16, ByteOrder::little>(
		node,
		offset + ValueLengthOffset,
		static_cast<uint16>(entry.value.size() | flag));
	std::ranges::copy(entry.key, node.subspan(offset + EntryHeaderBytes).begin());
	std::ranges::copy(entry.value, node.subspan(offset + EntryHeaderBytes + entry.key.size()).begin());
	return EntryHeaderBytes + entry.key.size() + entry.value.size();
}


// Writes a node image that holds the given entries, in order. Returns the used length.
inline std::size_t BuildNode(std::span<uint8> image, std::span<const EntryInput> entries) {
	std::size_t position = NodeHeaderBytes;
	for (const EntryInput& entry : entries) {
		position += WriteEntryAt(image, position, entry);
	}
	SetNodeHeader(image, entries.size(), position);
	return position;
}


// Writes into image the entries of source, with the removeCount entries from removeFrom replaced by inserted. Returns the used length.
// The image must have room for the result.
inline std::size_t ComposeNode(
	std::span<uint8> image,
	std::span<const uint8> source,
	std::size_t removeFrom,
	std::size_t removeCount,
	std::span<const EntryInput> inserted)
{
	const std::size_t sourceCount = NodeCount(source);
	const std::size_t sourceUsed = NodeUsedBytes(source);
	const std::size_t removeStart = EntryOffset(source, removeFrom);
	const std::size_t removeEnd = EntryOffset(source, removeFrom + removeCount);

	std::size_t position = NodeHeaderBytes;
	std::ranges::copy(source.subspan(NodeHeaderBytes, removeStart - NodeHeaderBytes), image.subspan(position).begin());
	position += removeStart - NodeHeaderBytes;
	for (const EntryInput& entry : inserted) {
		position += WriteEntryAt(image, position, entry);
	}
	std::ranges::copy(source.subspan(removeEnd, sourceUsed - removeEnd), image.subspan(position).begin());
	position += sourceUsed - removeEnd;

	SetNodeHeader(image, sourceCount - removeCount + inserted.size(), position);
	return position;
}


// Writes into image the entries of left followed by the entries of right. In an internal node the first entry of right takes
// separatorKey as its key, because the first key of every internal node is an empty sentinel and right's sentinel is replaced by the
// separator the parent holds for it. Returns the used length.
inline std::size_t ComposeSiblings(
	std::span<uint8> image,
	std::span<const uint8> left,
	std::span<const uint8> right,
	std::span<const uint8> separatorKey,
	bool internal)
{
	const std::size_t leftUsed = NodeUsedBytes(left);
	const std::size_t rightUsed = NodeUsedBytes(right);

	std::ranges::copy(left.subspan(NodeHeaderBytes, leftUsed - NodeHeaderBytes), image.subspan(NodeHeaderBytes).begin());
	std::size_t position = NodeHeaderBytes + (leftUsed - NodeHeaderBytes);

	std::size_t rightStart = NodeHeaderBytes;
	if (internal) {
		const EntryView first = ReadEntry(right, NodeHeaderBytes);
		const EntryInput joined {separatorKey, first.value};
		position += WriteEntryAt(image, position, joined);
		rightStart = NodeHeaderBytes + first.length;
	}
	std::ranges::copy(right.subspan(rightStart, rightUsed - rightStart), image.subspan(position).begin());
	position += rightUsed - rightStart;

	SetNodeHeader(image, NodeCount(left) + NodeCount(right), position);
	return position;
}


// Index of the child an internal node routes key to: the last entry whose key is not greater than key.
inline std::size_t ChildIndex(std::span<const uint8> node, std::span<const uint8> key) {
	const std::size_t count = NodeCount(node);
	std::size_t index = 0;
	std::size_t offset = NodeHeaderBytes;
	for (std::size_t current = 0; current < count; current++) {
		const EntryView entry = ReadEntry(node, offset);
		if (std::ranges::lexicographical_compare(key, entry.key)) {
			break;
		}
		index = current;
		offset += entry.length;
	}
	return index;
}


// Index of the first entry whose key is not less than key, or greater than key when strict. The count when none.
inline std::size_t LowerBound(std::span<const uint8> node, std::span<const uint8> key, bool strict) {
	const std::size_t count = NodeCount(node);
	std::size_t offset = NodeHeaderBytes;
	for (std::size_t index = 0; index < count; index++) {
		const EntryView entry = ReadEntry(node, offset);
		// Entries are skipped while they are below the key (or, when strict, not above it).
		const bool skip = strict
			? !std::ranges::lexicographical_compare(key, entry.key)
			: std::ranges::lexicographical_compare(entry.key, key);
		if (!skip) {
			return index;
		}
		offset += entry.length;
	}
	return count;
}


inline PageReference ReadReference(std::span<const uint8> value) {
	const uint64 segmentSequence = ByteConverter::Get<uint64, ByteOrder::little>(value, 0);
	const uint32 slot = ByteConverter::Get<uint32, ByteOrder::little>(value, ReferenceSlotOffset);

	PageReference reference;
	if (segmentSequence == PendingSequence) {
		reference.pending = true;
		reference.frame = slot;
	} else {
		reference.address = PageAddress {segmentSequence, slot};
	}
	return reference;
}


inline void WriteReference(std::span<uint8> value, const PageReference& reference) {
	const uint64 segmentSequence = reference.pending ? PendingSequence : reference.address.segmentSequence;
	const uint32 slot = reference.pending ? reference.frame : reference.address.slot;
	ByteConverter::Put<uint64, ByteOrder::little>(value, 0, segmentSequence);
	ByteConverter::Put<uint32, ByteOrder::little>(value, ReferenceSlotOffset, slot);
}


// Checks a committed node before any of its fields is used. The page header must name a data page of the tree's object, the used
// bytes must lie within the payload, the entries must walk exactly to the used bytes with lengths within the limits, and an internal node
// must have at least one entry, each holding a committed reference. Fails with dataCorrupted.
inline ResultStatus ValidateNode(std::span<const uint8> payload, const FrameState& state, const NodeLimits& limits) {
	if (state.pageType != PageType::data || state.objectId != limits.objectId) {
		return ResultStatus::dataCorrupted;
	}
	// The payload area is one frame, so the page's own length is the limit for the used bytes.
	if (state.payloadLength > payload.size()) {
		return ResultStatus::dataCorrupted;
	}
	const std::size_t used = NodeUsedBytes(payload);
	if (used < NodeHeaderBytes || used > state.payloadLength) {
		return ResultStatus::dataCorrupted;
	}

	const bool internal = state.level > 0;
	const std::size_t count = NodeCount(payload);
	if (internal && count == 0) {
		return ResultStatus::dataCorrupted;
	}
	std::size_t offset = NodeHeaderBytes;
	for (std::size_t index = 0; index < count; index++) {
		// Every length is read only after the entry header is known to lie within the used bytes.
		if (used - offset < EntryHeaderBytes) {
			return ResultStatus::dataCorrupted;
		}
		const std::size_t keyLength = ByteConverter::Get<uint16, ByteOrder::little>(payload, offset + KeyLengthOffset);
		const uint16 rawValueLength = ByteConverter::Get<uint16, ByteOrder::little>(payload, offset + ValueLengthOffset);
		const std::size_t valueLength = rawValueLength & ValueLengthMask;
		const bool overflow = (rawValueLength & OverflowFlag) != 0;
		if (keyLength > limits.maximumKeyBytes) {
			return ResultStatus::dataCorrupted;
		}
		if (!overflow && valueLength > limits.maximumInlineValueBytes) {
			return ResultStatus::dataCorrupted;
		}
		if (EntryHeaderBytes + keyLength + valueLength > used - offset) {
			return ResultStatus::dataCorrupted;
		}
		const std::span<const uint8> key = payload.subspan(offset + EntryHeaderBytes, keyLength);
		const std::span<const uint8> value = payload.subspan(offset + EntryHeaderBytes + keyLength, valueLength);
		if (internal) {
			if (overflow || valueLength != ReferenceBytes) {
				return ResultStatus::dataCorrupted;
			}
			// A committed page never holds a pending reference: those only name frames of the batch that wrote them.
			if (ByteConverter::Get<uint64, ByteOrder::little>(value, 0) == PendingSequence) {
				return ResultStatus::dataCorrupted;
			}
		} else if (overflow) {
			// An overflow descriptor: only in a tree that allows overflow, of the exact size, whose first page is committed and whose total
			// lies above the inline limit and within the value limit.
			if (!limits.allowOverflow || valueLength != OverflowDescriptorBytes) {
				return ResultStatus::dataCorrupted;
			}
			if (ByteConverter::Get<uint64, ByteOrder::little>(value, 0) == PendingSequence) {
				return ResultStatus::dataCorrupted;
			}
			const std::size_t total = ByteConverter::Get<uint32, ByteOrder::little>(value, OverflowLengthOffset);
			if (total <= limits.maximumInlineValueBytes || total > limits.maximumValueBytes) {
				return ResultStatus::dataCorrupted;
			}
		} else if (limits.leafValueIsValid != nullptr && !limits.leafValueIsValid(key, value)) {
			return ResultStatus::dataCorrupted;
		}
		offset += EntryHeaderBytes + keyLength + valueLength;
	}
	if (offset != used) {
		return ResultStatus::dataCorrupted;
	}
	return ResultStatus::ok;
}


}  // namespace EBDB::BTree
