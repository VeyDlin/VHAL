#include "SizeDisk.h"
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The baseline of every row: the same medium and the same loop as the probes, with no detection in it. A probe minus this
// baseline is the cost of the schemes or probes the program names.

uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeDisk disk;
	std::array<uint8, 512> scratch{};
	ResultStatus status = disk.Read(0, scratch);

	uint64 sum = 0;
	for (std::size_t index = 0; index < length; index++) {
		sum += data[index];
	}

	sum += scratch[0];
	return status == ResultStatus::ok ? sum : sum + 1;
}
