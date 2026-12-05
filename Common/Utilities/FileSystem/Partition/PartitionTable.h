#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The range of blocks of one partition: the first block on the medium, and the number of blocks. A block number is 32 bits, as
// IBlockDevice numbers them.
struct PartitionRange {
	uint32 firstBlock = 0;
	uint32 blockCount = 0;
};


// A fixed list of partitions, filled by a partition scheme. The capacity is a template parameter, so a build holds only the
// entries it can use. Add refuses a range of no blocks, a range whose last block is past the highest block a 32-bit number
// addresses, and a range that overlaps one already in the table.
//
// Usage:
//   PartitionTable<4> table;
//   ResultStatus status = PartitionDetector<4, MbrPartitionScheme>::Detect(disk, scratch, table);
template<uint32 MaxPartitions>
class PartitionTable {
	static_assert(MaxPartitions > 0, "PartitionTable: a table holds at least one partition");


public:
	std::array<PartitionRange, MaxPartitions> partitions{};
	uint32 count = 0;


	// Adds one partition, or returns why it cannot be added: invalidParameter for no blocks, outOfRange for a last block past
	// 0xFFFFFFFF, invalidData for an overlap, and filled when the table already holds MaxPartitions entries.
	ResultStatus Add(PartitionRange range) {
		if (range.blockCount == 0) {
			return ResultStatus::invalidParameter;
		}

		if (static_cast<uint64>(range.firstBlock) + range.blockCount > 0x100000000ull) {
			return ResultStatus::outOfRange;
		}

		if (Overlaps(range)) {
			return ResultStatus::invalidData;
		}

		if (count == MaxPartitions) {
			return ResultStatus::filled;
		}

		partitions[count] = range;
		count++;
		return ResultStatus::ok;
	}


	// The number of partitions in the table.
	uint32 Count() const {
		return count;
	}


	// One partition. The index must be below Count().
	PartitionRange At(uint32 index) const {
		return partitions[index];
	}


private:
	// Whether range shares a block with a partition already in the table. The end is one past the last block, in 64 bits, so
	// the addition cannot wrap.
	bool Overlaps(PartitionRange range) const {
		uint64 end = static_cast<uint64>(range.firstBlock) + range.blockCount;
		for (uint32 index = 0; index < count; index++) {
			uint64 otherEnd = static_cast<uint64>(partitions[index].firstBlock) + partitions[index].blockCount;
			if (range.firstBlock < otherEnd && partitions[index].firstBlock < end) {
				return true;
			}
		}

		return false;
	}
};
