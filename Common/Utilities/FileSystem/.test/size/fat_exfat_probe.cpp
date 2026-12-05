#include "SizeDisk.h"
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Volume/ExFatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/FatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/VolumeProbe.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The same probe list with exFAT added. The row minus the FAT row is what exFAT costs.

uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeDisk disk;
	std::array<uint8, 4096> scratch{};
	FileSystemType type = FileSystemType::unknown;
	ResultStatus status = VolumeProbe<FatBootSectorProbe, ExFatBootSectorProbe>::Probe(disk, scratch, type);

	uint64 sum = static_cast<uint64>(type);
	for (std::size_t index = 0; index < length; index++) {
		sum += data[index];
	}

	return status == ResultStatus::ok ? sum : sum + 1;
}
