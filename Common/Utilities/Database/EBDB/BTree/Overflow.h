#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Database/EBDB/BTree/Node.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <cstddef>
#include <limits>
#include <span>


// Overflow pages hold the value of a leaf row that is too large to keep inline. A value is a chain of pages, each holding one chunk of its
// bytes and a reference to the next page. Every page also names the key of the row it belongs to, so the cleaner can find the row again.
//
// Page payload: owner key length (2 bytes), owner key, next reference (12 bytes; the pending marker on the last page), chunk length (4 bytes),
// then the chunk. The leaf entry of the row holds the descriptor: the reference of the first page (12 bytes) and the total length (4 bytes).


namespace EBDB::BTree {


inline constexpr std::size_t OverflowKeyLengthBytes = 2;
inline constexpr std::size_t OverflowChunkLengthBytes = 4;

// Index of an entry of the batch's overflow table, and the marker of an entry with no next page.
using OverflowIndex = uint32;
inline constexpr OverflowIndex NoOverflowIndex = std::numeric_limits<OverflowIndex>::max();


// Offset of the next reference in an overflow payload whose owner key has keyLength bytes.
inline std::size_t OverflowNextOffset(std::size_t keyLength) {
	return OverflowKeyLengthBytes + keyLength;
}


// Offset of the chunk length, which follows the next reference.
inline std::size_t OverflowChunkLengthOffset(std::size_t keyLength) {
	return OverflowNextOffset(keyLength) + ReferenceBytes;
}


// Offset of the chunk bytes.
inline std::size_t OverflowChunkOffset(std::size_t keyLength) {
	return OverflowChunkLengthOffset(keyLength) + OverflowChunkLengthBytes;
}


// Bytes of chunk that one overflow page of a row with keyLength bytes of key can hold.
inline std::size_t OverflowChunkCapacity(std::size_t payloadBytes, std::size_t keyLength) {
	const std::size_t header = OverflowChunkOffset(keyLength);
	return payloadBytes > header ? payloadBytes - header : 0;
}


// Writes the descriptor of an overflow value into a leaf value.
inline void WriteOverflowDescriptor(std::span<uint8> value, const PageReference& first, std::size_t totalLength) {
	WriteReference(value.first(ReferenceBytes), first);
	ByteConverter::Put<uint32, ByteOrder::little>(value, OverflowLengthOffset, static_cast<uint32>(totalLength));
}


// The first page of a descriptor.
inline PageReference DescriptorFirst(std::span<const uint8> value) {
	return ReadReference(value.first(ReferenceBytes));
}


// The total length a descriptor records.
inline std::size_t DescriptorTotal(std::span<const uint8> value) {
	return ByteConverter::Get<uint32, ByteOrder::little>(value, OverflowLengthOffset);
}


// One page of the batch's overflow chain: a pending page that the commit writes if the chain is still live when it commits.
struct OverflowEntry {
	OverflowIndex nextIndex = NoOverflowIndex;
	uint32 chunkLength = 0;
	uint32 batchPosition = 0;
	// Object id of the tree the row belongs to, written into the page.
	uint32 objectId = 0;
	bool live = false;
};


// The overflow pages of the open batch. Each entry has a payload slot in the workspace, which holds the page as the commit writes it. The
// table never allocates: its entries and workspace are arena spans.
class OverflowBatch {
private:
	std::span<OverflowEntry> entries {};
	std::span<uint8> workspace {};
	std::size_t payloadBytes = 0;


public:
	OverflowBatch(std::span<OverflowEntry> entryTable, std::span<uint8> payloadArea, std::size_t payloadBytesPerPage) :
		entries(entryTable),
		workspace(payloadArea),
		payloadBytes(payloadBytesPerPage)
	{
	}


	// Number of entries the table holds.
	std::size_t Capacity() const {
		return entries.size();
	}


	// Number of entries that are live.
	std::size_t LiveCount() const {
		std::size_t count = 0;
		for (const OverflowEntry& entry : entries) {
			if (entry.live) {
				count += 1;
			}
		}
		return count;
	}


	// Marks count free entries live and links them into a chain, in the order returned. Returns false when fewer entries are free; then
	// nothing is marked.
	bool Allocate(std::size_t count, std::span<OverflowIndex> indexesOut) {
		std::size_t found = 0;
		for (std::size_t index = 0; index < entries.size() && found < count; index++) {
			if (!entries[index].live) {
				indexesOut[found] = static_cast<OverflowIndex>(index);
				found += 1;
			}
		}
		if (found < count) {
			return false;
		}
		for (std::size_t position = 0; position < count; position++) {
			OverflowEntry& entry = entries[indexesOut[position]];
			entry.live = true;
			entry.nextIndex = position + 1 < count ? indexesOut[position + 1] : NoOverflowIndex;
			entry.chunkLength = 0;
			entry.batchPosition = 0;
		}
		return true;
	}


	// The payload slot of an entry.
	std::span<uint8> Payload(OverflowIndex index) {
		return workspace.subspan(static_cast<std::size_t>(index) * payloadBytes, payloadBytes);
	}


	std::span<const uint8> Payload(OverflowIndex index) const {
		return std::span<const uint8>(workspace).subspan(static_cast<std::size_t>(index) * payloadBytes, payloadBytes);
	}


	OverflowEntry& Entry(OverflowIndex index) {
		return entries[index];
	}


	const OverflowEntry& Entry(OverflowIndex index) const {
		return entries[index];
	}


	// Frees a whole chain that starts at index. A chain the batch never saw is not in the table, so the caller only calls this on chains
	// the batch allocated.
	void ReleaseChain(OverflowIndex index) {
		OverflowIndex current = index;
		while (current != NoOverflowIndex && entries[current].live) {
			const OverflowIndex next = entries[current].nextIndex;
			entries[current].live = false;
			entries[current].nextIndex = NoOverflowIndex;
			current = next;
		}
	}


	// Frees every entry: the batch is committed or aborted.
	void Clear() {
		for (OverflowEntry& entry : entries) {
			entry.live = false;
			entry.nextIndex = NoOverflowIndex;
			entry.chunkLength = 0;
			entry.batchPosition = 0;
		}
	}
};


}  // namespace EBDB::BTree
