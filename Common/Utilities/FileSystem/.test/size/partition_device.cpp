#include "SizeDisk.h"
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Partition/PartitionBlockDevice.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The partition block device alone: Attach and one read through the slice.

uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeDisk disk;
	PartitionBlockDevice partition(disk, {0, 8});
	ResultStatus status = partition.Attach();
	std::array<uint8, 512> block{};
	if (status == ResultStatus::ok) {
		status = partition.Read(0, block);
	}

	uint64 sum = block[0];
	for (std::size_t index = 0; index < length; index++) {
		sum += data[index];
	}

	return status == ResultStatus::ok ? sum : sum + 1;
}
