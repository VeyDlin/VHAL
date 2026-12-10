#include "SizeDisk.h"
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The exFAT read-only module: mount, open, read and close. The medium is zero, so the mount fails at run time, but the compiler
// cannot fold the virtual reads, and the mount and read code is linked.

uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeDisk disk;
	ExFatFileSystem<512, 4, 2, 128, 256> fileSystem;
	ResultStatus status = fileSystem.Mount(disk);

	FileHandle handle;
	std::array<uint8, 32> buffer{};
	std::size_t count = 0;
	if (status == ResultStatus::ok) {
		status = fileSystem.Open("/A.TXT", OpenMode::read, handle);
		if (status == ResultStatus::ok) {
			status = fileSystem.Read(handle, buffer, count);
			fileSystem.Close(handle);
		}
	}

	uint64 sum = count + static_cast<uint64>(status);
	for (std::size_t index = 0; index < length; index++) {
		sum += data[index];
	}

	return sum;
}
