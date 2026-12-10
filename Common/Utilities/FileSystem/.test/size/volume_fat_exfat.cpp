#include "SizeDisk.h"
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The Volume over the FAT module and the exFAT module: the variant holds the larger of the two, the mount tries FAT and then exFAT,
// and the interface call goes into the mounted module.

uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeDisk disk;
	Volume<FatFileSystem<512, 4, 2, 128, 256, true>, ExFatFileSystem<512, 4, 2, 128, 256>> volume;
	ResultStatus status = volume.Mount(disk);

	FileHandle handle;
	std::array<uint8, 32> buffer{};
	std::size_t count = 0;
	if (status == ResultStatus::ok) {
		status = volume.Interface().Open("/A.TXT", OpenMode::read, handle);
		if (status == ResultStatus::ok) {
			status = volume.Interface().Read(handle, buffer, count);
			volume.Interface().Close(handle);
		}
	}

	uint64 sum = count + static_cast<uint64>(status);
	for (std::size_t index = 0; index < length; index++) {
		sum += data[index];
	}

	return sum;
}
