#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>

#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>


// The segment usage table, as one page. Every commit writes a usage page into its own segment, after its data pages, and the root payload
// points to it. The page lists every segment the store still keeps, oldest first: the live pages each one holds after the commit, and the
// commit at which its live count last fell to zero. Counts are exact: the commit adds its own pages and subtracts each page it replaced, so
// the table after a commit equals the table a recovery would derive from the pages reachable from that commit.
//
// The usage page is one page, so the table holds at most UsageCapacity entries; the database refuses a configuration whose segment limit
// does not fit.


namespace EBDB::Storage {


// Object id of the usage page. No tree has it.
inline constexpr uint32 UsageObjectId = 0xFFFFFFFEU;

// Entries of the usage page: a count (4 bytes), then one entry per segment: sequence (8), live count (4), zeroed commit (8).
inline constexpr std::size_t UsageCountBytes = 4;
inline constexpr std::size_t UsageEntryBytes = 20;


// Live pages of one segment after a commit.
struct UsageEntry {
    uint64 segmentSequence = 0;
    uint32 liveCount = 0;
    // The commit whose publication left the live count at zero, or zero while the count is above zero.
    uint64 zeroedAtCommit = 0;
};


// Entries that one usage page holds for a payload of this many bytes.
inline std::size_t UsageCapacity(std::size_t payloadBytes) {
	if (payloadBytes < UsageCountBytes) {
		return 0;
	}
	return (payloadBytes - UsageCountBytes) / UsageEntryBytes;
}


// Writes the entries into a usage payload, and zeroes the rest of it. The caller keeps the entries within UsageCapacity.
inline void EncodeUsagePayload(std::span<uint8> payload, std::span<const UsageEntry> entries) {
	std::ranges::fill(payload, uint8 {0});
	ByteConverter::Put<uint32, ByteOrder::little>(payload, 0, static_cast<uint32>(entries.size()));
	std::size_t offset = UsageCountBytes;
	for (const UsageEntry& entry : entries) {
		ByteConverter::Put<uint64, ByteOrder::little>(payload, offset, entry.segmentSequence);
		ByteConverter::Put<uint32, ByteOrder::little>(payload, offset + 8, entry.liveCount);
		ByteConverter::Put<uint64, ByteOrder::little>(payload, offset + 12, entry.zeroedAtCommit);
		offset += UsageEntryBytes;
	}
}


// Reads and checks a usage payload. The entries must be between one and the capacity of the page, their sequences must count up (gaps are
// segments that were retired below the anchor), no count may exceed the slots of a segment, a live segment has no zeroed commit, and a
// zeroed one zeroed no later than the last commit.
// Writes the entries into entriesOut and their number into countOut. Fails with dataCorrupted otherwise.
inline ResultStatus DecodeUsagePayload(
	std::span<const uint8> payload,
	std::size_t slotsPerSegment,
	uint64 lastCommitSequence,
	std::span<UsageEntry> entriesOut,
	std::size_t& countOut)
{
	if (payload.size() < UsageCountBytes) {
		return ResultStatus::dataCorrupted;
	}
	const std::size_t count = ByteConverter::Get<uint32, ByteOrder::little>(payload, 0);
	if (count == 0 || count > UsageCapacity(payload.size()) || count > entriesOut.size()) {
		return ResultStatus::dataCorrupted;
	}
	std::size_t offset = UsageCountBytes;
	for (std::size_t index = 0; index < count; index++) {
		UsageEntry entry;
		entry.segmentSequence = ByteConverter::Get<uint64, ByteOrder::little>(payload, offset);
		entry.liveCount = ByteConverter::Get<uint32, ByteOrder::little>(payload, offset + 8);
		entry.zeroedAtCommit = ByteConverter::Get<uint64, ByteOrder::little>(payload, offset + 12);
		offset += UsageEntryBytes;

		if (index > 0 && entry.segmentSequence <= entriesOut[index - 1].segmentSequence) {
			return ResultStatus::dataCorrupted;
		}
		if (entry.liveCount > slotsPerSegment) {
			return ResultStatus::dataCorrupted;
		}
		if (entry.liveCount > 0 && entry.zeroedAtCommit != 0) {
			return ResultStatus::dataCorrupted;
		}
		if (entry.liveCount == 0 && entry.zeroedAtCommit > lastCommitSequence) {
			return ResultStatus::dataCorrupted;
		}
		entriesOut[index] = entry;
	}
	countOut = count;
	return ResultStatus::ok;
}


}  // namespace EBDB::Storage
