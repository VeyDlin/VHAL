#pragma once
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// The FAT12, FAT16 and FAT32 boot sector, from Microsoft's FAT32 File System Specification, version 1.03: the BPB fields of
// "Boot Sector and BPB" and the type determination of "FAT Type Determination". The type is the count of data clusters, computed
// from the BPB fields, and nothing else: the text at BS_FilSysType is informational and is not read here.
//
// The probe checks what makes a boot sector usable before it trusts its geometry: the 0x55 0xAA signature at bytes 510 and 511
// (FAT specification, the note after the FAT32 structure), a power-of-two sector size from 512 to 4096, a power-of-two cluster
// size up to 128 sectors, a reserved region and a FAT count above zero, a non-zero sector count and FAT size, a data region with
// at least one cluster, and a FAT large enough for the clusters it describes. The fields a FAT type requires to be zero (the
// 16-bit sector count, the root entry count and the FAT size of FAT32) must be zero, and a FAT12 or FAT16 volume must have a
// 16-bit FAT size and a root directory.
//
// A boot sector whose total sector count is larger than the volume is refused: the FAT specification says that such a volume is
// damaged or malformed.
class FatBootSectorProbe {
public:
	// The type of the volume whose first sector is bootSector and whose medium holds volumeBytes bytes, or unknown. The sector
	// must hold at least the first 512 bytes; a larger span is read only in that part.
	static FileSystemType Probe(std::span<const uint8> bootSector, uint64 volumeBytes) {
		if (bootSector.size() < 512) {
			return FileSystemType::unknown;
		}

		if (bootSector[510] != 0x55 || bootSector[511] != 0xAA) {
			return FileSystemType::unknown;
		}

		uint32 bytesPerSector = ByteOrderCodec::Get<uint16, ByteOrder::little>(bootSector, 11);
		if (!IsPowerOfTwo(bytesPerSector) || bytesPerSector < 512 || bytesPerSector > 4096) {
			return FileSystemType::unknown;
		}

		uint32 sectorsPerCluster = bootSector[13];
		if (!IsPowerOfTwo(sectorsPerCluster) || sectorsPerCluster > 128) {
			return FileSystemType::unknown;
		}

		uint32 reservedSectors = ByteOrderCodec::Get<uint16, ByteOrder::little>(bootSector, 14);
		if (reservedSectors == 0) {
			return FileSystemType::unknown;
		}

		uint32 fatCount = bootSector[16];
		if (fatCount != 1 && fatCount != 2) {
			return FileSystemType::unknown;
		}

		uint32 rootEntries = ByteOrderCodec::Get<uint16, ByteOrder::little>(bootSector, 17);
		if (rootEntries != 0 && ((rootEntries * 32) & (bytesPerSector - 1)) != 0) {
			return FileSystemType::unknown;
		}
		uint32 totalSectors16 = ByteOrderCodec::Get<uint16, ByteOrder::little>(bootSector, 19);
		uint32 fatSize16 = ByteOrderCodec::Get<uint16, ByteOrder::little>(bootSector, 22);
		uint32 totalSectors32 = ByteOrderCodec::Get<uint32, ByteOrder::little>(bootSector, 32);
		uint32 fatSize32 = ByteOrderCodec::Get<uint32, ByteOrder::little>(bootSector, 36);

		uint64 totalSectors = totalSectors16 != 0 ? totalSectors16 : totalSectors32;
		uint64 fatSize = fatSize16 != 0 ? fatSize16 : fatSize32;
		if (totalSectors == 0 || fatSize == 0) {
			return FileSystemType::unknown;
		}

		// The sector and cluster sizes are powers of two, so the two divisions are shifts and no 64-bit division helper
		// is linked.
		uint32 sectorShift = bytesPerSector == 512 ? 9 : bytesPerSector == 1024 ? 10 : bytesPerSector == 2048 ? 11 : 12;
		uint32 spcShift = sectorsPerCluster == 1 ? 0 : sectorsPerCluster == 2 ? 1 : sectorsPerCluster == 4 ? 2 : sectorsPerCluster == 8 ? 3 : sectorsPerCluster == 16 ? 4 : sectorsPerCluster == 32 ? 5 : sectorsPerCluster == 64 ? 6 : 7;
		uint64 rootDirSectors = (static_cast<uint64>(rootEntries) * 32 + bytesPerSector - 1) >> sectorShift;
		uint64 overhead = reservedSectors + static_cast<uint64>(fatCount) * fatSize + rootDirSectors;
		if (overhead >= totalSectors) {
			return FileSystemType::unknown;
		}

		uint64 clusterCount = (totalSectors - overhead) >> spcShift;
		if (clusterCount == 0) {
			return FileSystemType::unknown;
		}

		FileSystemType type = FileSystemType::fat32;
		if (clusterCount < 4085) {
			type = FileSystemType::fat12;
		} else if (clusterCount < 65525) {
			type = FileSystemType::fat16;
		}

		if (type == FileSystemType::fat32) {
			if (fatSize16 != 0 || rootEntries != 0 || totalSectors16 != 0) {
				return FileSystemType::unknown;
			}
		} else {
			if (fatSize16 == 0 || rootEntries == 0) {
				return FileSystemType::unknown;
			}
		}

		uint32 bitsPerEntry = type == FileSystemType::fat12 ? 12 : type == FileSystemType::fat16 ? 16 : 32;
		uint64 neededFatBytes = ((clusterCount + 2) * bitsPerEntry + 7) / 8;
		if (neededFatBytes > fatSize * bytesPerSector) {
			return FileSystemType::unknown;
		}

		if (totalSectors * bytesPerSector > volumeBytes) {
			return FileSystemType::unknown;
		}

		return type;
	}


private:
	static bool IsPowerOfTwo(uint32 value) {
		return value != 0 && (value & (value - 1)) == 0;
	}
};
