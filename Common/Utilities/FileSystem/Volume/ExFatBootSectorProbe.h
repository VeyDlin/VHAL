#pragma once
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// The exFAT main boot sector, from Microsoft's exFAT specification, 3.1 and Table 4: JumpBoot "EB 76 90" at byte 0 (3.1.1),
// FileSystemName "EXFAT   " at byte 3 (3.1.2), MustBeZero at bytes 11 to 63 (3.1.3), VolumeLength at byte 72 (3.1.5),
// BytesPerSectorShift at byte 108 (3.1.14), SectorsPerClusterShift at byte 109 (3.1.15), NumberOfFats at byte 110 (3.1.16) and
// BootSignature 0xAA55 at byte 510 (3.1.20).
//
// The probe checks the two signatures and the mandatory fields that bound the volume: the sector shift is 9 to 12, the cluster
// shift is at most 25 minus the sector shift, the FAT count is one or two, the volume length is not zero and fits the medium.
class ExFatBootSectorProbe {
public:
	// exFat when bootSector is the main boot sector of an exFAT volume that fits volumeBytes, otherwise unknown. The sector must
	// hold at least the first 512 bytes.
	static FileSystemType Probe(std::span<const uint8> bootSector, uint64 volumeBytes) {
		if (bootSector.size() < 512) {
			return FileSystemType::unknown;
		}

		if (bootSector[0] != 0xEB || bootSector[1] != 0x76 || bootSector[2] != 0x90) {
			return FileSystemType::unknown;
		}

		const char name[8] = {'E', 'X', 'F', 'A', 'T', ' ', ' ', ' '};
		for (uint32 index = 0; index < 8; index++) {
			if (bootSector[3 + index] != static_cast<uint8>(name[index])) {
				return FileSystemType::unknown;
			}
		}

		for (uint32 index = 11; index < 64; index++) {
			if (bootSector[index] != 0) {
				return FileSystemType::unknown;
			}
		}

		uint32 sectorShift = bootSector[108];
		if (sectorShift < 9 || sectorShift > 12) {
			return FileSystemType::unknown;
		}

		uint32 clusterShift = bootSector[109];
		if (clusterShift > 25 - sectorShift) {
			return FileSystemType::unknown;
		}

		uint32 fatCount = bootSector[110];
		if (fatCount != 1 && fatCount != 2) {
			return FileSystemType::unknown;
		}

		if (ByteOrderCodec::Get<uint16, ByteOrder::little>(bootSector, 510) != 0xAA55) {
			return FileSystemType::unknown;
		}

		uint64 volumeLength = ByteOrderCodec::Get<uint64, ByteOrder::little>(bootSector, 72);
		uint64 sectorBytes = static_cast<uint64>(1) << sectorShift;
		if (volumeLength == 0 || volumeLength > volumeBytes / sectorBytes) {
			return FileSystemType::unknown;
		}

		return FileSystemType::exFat;
	}
};
