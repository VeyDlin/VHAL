#pragma once
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// The types a segment store shares with its users: the page kinds, the addresses of pages, the geometry of a store and what a
// commit reports. They are the public vocabulary of the storage layer, and the tree and the database use them too.


namespace EBDB {


// Kinds of page slot. Commit records are written by the store itself; Commit refuses them as input pages.
enum class PageType : uint8 {
	data = 1,
	commitRecord = 2,
	// One link of the chain that holds a value too large for a leaf.
	overflow = 3,
	// The segment usage table: live pages per segment, published by every commit.
	usage = 4,
};


// Largest root payload a commit carries. The catalog root and the usage-table root fit in it.
inline constexpr std::size_t maximumRootPayloadBytes = 64;


// Where a page lives: the segment file and the slot inside it. Slot 0 is the first page after the segment header.
struct PageAddress {
	uint64 segmentSequence = 0;
	uint32 slot = 0;


	friend bool operator==(const PageAddress& left, const PageAddress& right) = default;
};


// One page a commit publishes. The payload is opaque to the store and at most pageSize minus the page header.
struct PageInput {
	PageType type = PageType::data;
	uint8 level = 0;
	uint32 objectId = 0;
	std::span<const uint8> payload {};
};


// What the header of a page says about it, returned together with its payload.
struct PageInfo {
	PageType type = PageType::data;
	uint8 level = 0;
	uint32 objectId = 0;
	uint64 commitSequence = 0;
	std::size_t payloadLength = 0;
};


// Geometry of a store. Both values are fixed at creation and checked again at open.
struct SegmentStoreConfig {
	// Power of two from 512 to 8192.
	uint32 pageSize = 1024;
	// Multiple of pageSize, at least two pages. One page of each segment holds its header.
	uint32 segmentSize = 65536;
};


// What a successful commit wrote. Page i of the commit is at (segmentSequence, firstSlot + i). retirementFailed is set when the commit
// is durable but a segment file it retired could not be removed: that file is removed when the database is next opened.
struct CommitReceipt {
	uint64 sequence = 0;
	uint64 segmentSequence = 0;
	uint32 firstSlot = 0;
	uint32 pageCount = 0;
	bool retirementFailed = false;
};


}  // namespace EBDB
