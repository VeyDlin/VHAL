#pragma once
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/Database/EBDB/Storage/SegmentUsage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// The pages a batch releases: every committed page that a copy-on-write step replaced or dropped. The batch counts them per entry of the
// segment usage table, and the commit subtracts the counts from the table. The table holds the segments a committed page can be in, so a
// release outside it is a damaged store. Entries are counted by position in the table, not by segment sequence, because retirement leaves
// holes in the sequence range and the table is what is bounded.


namespace EBDB::BTree {


class ReleaseLedger {
private:
	std::span<uint32> counts {};
	std::span<const Storage::UsageEntry> entries {};


public:
	explicit ReleaseLedger(std::span<uint32> countTable) :
		counts(countTable)
	{
	}


	// Starts a batch over the entries of the usage table, with no release counted yet. The table must not hold more entries than counts.
	void Begin(std::span<const Storage::UsageEntry> tableEntries) {
		for (uint32& count : counts) {
			count = 0;
		}
		entries = tableEntries;
	}


	// Counts one committed page as released. A page in a segment the table does not hold fails with dataCorrupted.
	ResultStatus Release(PageAddress address) {
		for (std::size_t position = 0; position < entries.size(); position++) {
			if (entries[position].segmentSequence == address.segmentSequence) {
				counts[position] += 1;
				return ResultStatus::ok;
			}
		}
		return ResultStatus::dataCorrupted;
	}


	// Releases counted in the batch, by entry position in the table.
	std::span<const uint32> Counts() const {
		return std::span<const uint32>(counts).first(entries.size());
	}
};


}  // namespace EBDB::BTree
