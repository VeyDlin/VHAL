#include "SizeDisk.h"
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Partition/GptPartitionScheme.h>
#include <Utilities/FileSystem/Partition/MbrPartitionScheme.h>
#include <Utilities/FileSystem/Partition/PartitionDetector.h>
#include <Utilities/FileSystem/Partition/PartitionTable.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The same detector with the GPT scheme in the list. The row minus the MBR row is what GPT costs.

uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeDisk disk;
	std::array<uint8, 4096> scratch{};
	PartitionTable<4> table;
	ResultStatus status = PartitionDetector<4, MbrPartitionScheme, GptPartitionScheme>::Detect(disk, scratch, table);

	uint64 sum = table.Count();
	for (std::size_t index = 0; index < length; index++) {
		sum += data[index];
	}

	return status == ResultStatus::ok ? sum : sum + 1;
}
