#include "SizeDisk.h"
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The read-write FAT build: the read calls and the create, write, remove and mkdir calls, so the write path is linked too.

uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeDisk disk;
	FatFileSystem<512, 4, 2, 128, 256, true> fileSystem;
	ResultStatus status = fileSystem.Mount(disk);

	FileHandle handle;
	std::array<uint8, 8> buffer = {'n', 'e', 'w', ' ', 'd', 'a', 't', 'a'};
	std::size_t written = 0;
	if (status == ResultStatus::ok) {
		status = fileSystem.Open("/A.TXT", OpenMode::read | OpenMode::write | OpenMode::create, handle);
		if (status == ResultStatus::ok) {
			status = fileSystem.Write(handle, buffer, written);
			fileSystem.Close(handle);
		}

		fileSystem.Remove("/A.TXT");
		fileSystem.MakeDirectory("/D");
	}

	uint64 sum = written + static_cast<uint64>(status);
	for (std::size_t index = 0; index < length; index++) {
		sum += data[index];
	}

	return sum;
}
