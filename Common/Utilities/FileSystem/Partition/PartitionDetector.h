#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Partition/PartitionTable.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// Detects the partition table of a medium by trying a list of partition schemes in order. The list is the template arguments,
// so a build pays only for the schemes it names: a build that lists MbrPartitionScheme alone compiles no GPT code.
//
//   PartitionTable<8> table;
//   std::array<uint8, 4096> scratch;
//   ResultStatus status = PartitionDetector<8, MbrPartitionScheme, GptPartitionScheme>::Detect(disk, scratch, table);
//
// Each scheme is a type with a static member template Detect<MaxPartitions>(IBlockDevice&, std::span<uint8>,
// PartitionTable<MaxPartitions>&). A scheme returns notRecognized when the medium does not hold its layout, and the detector
// then tries the next scheme with the table emptied. The first other result is the detector's result: ok, invalidData, filled,
// or the error of a read. When every scheme answers notRecognized, the result is notRecognized.
//
// The scratch span must hold at least one block of the device. A device block smaller than 512 bytes cannot hold a partition
// table, and is refused with notSupported.
template<uint32 MaxPartitions, typename... Schemes>
class PartitionDetector {
	static_assert(sizeof...(Schemes) > 0, "PartitionDetector: the list holds at least one partition scheme");


public:
	static ResultStatus Detect(IBlockDevice& device, std::span<uint8> scratch, PartitionTable<MaxPartitions>& table) {
		table.count = 0;

		uint32 blockSize = device.GetBlockSize();
		if (blockSize < 512) {
			return ResultStatus::notSupported;
		}

		if (scratch.size() < blockSize) {
			return ResultStatus::invalidParameter;
		}

		return Run<Schemes...>(device, scratch, table);
	}


private:
	// One scheme of the list: its result ends the search unless it is notRecognized, in which case the rest of the list follows.
	template<typename First, typename... Rest>
	static ResultStatus Run(IBlockDevice& device, std::span<uint8> scratch, PartitionTable<MaxPartitions>& table) {
		table.count = 0;
		ResultStatus status = First::template Detect<MaxPartitions>(device, scratch, table);
		if constexpr (sizeof...(Rest) > 0) {
			if (status == ResultStatus::notRecognized) {
				return Run<Rest...>(device, scratch, table);
			}
		}

		return status;
	}
};
