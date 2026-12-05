#pragma once
#include <Utilities/DataTypes.h>


// The file system a volume probe recognized. unknown means that no probe of the list recognized the boot sector, so the volume
// may hold another file system or may be damaged.
enum class FileSystemType : uint8 {
	unknown,
	fat12,
	fat16,
	fat32,
	exFat,
};
