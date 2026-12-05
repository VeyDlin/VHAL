#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// Names the file system of a volume by trying a list of boot-sector probes in order. The list is the template arguments, so a
// build pays only for the probes it names: a build with FatBootSectorProbe alone has no exFAT code in it.
//
//   std::array<uint8, 4096> scratch;
//   FileSystemType type = FileSystemType::unknown;
//   ResultStatus status = VolumeProbe<FatBootSectorProbe, ExFatBootSectorProbe>::Probe(volume, scratch, type);
//
// Each probe is a type with a static member Probe(std::span<const uint8> bootSector, uint64 volumeBytes) that returns the
// FileSystemType it recognized, or unknown. The first probe that answers a type other than unknown ends the search.
//
// The driver reads the first block of the volume, so scratch must hold at least one block. The result is ok with the type, or
// unknown when no probe recognized the sector; the read error is returned as it is. A block smaller than 512 bytes cannot hold a
// boot sector and is notSupported; a scratch span that is too small is invalidParameter.
template<typename... Probes>
class VolumeProbe {
	static_assert(sizeof...(Probes) > 0, "VolumeProbe: the list holds at least one file system probe");


public:
	static ResultStatus Probe(IBlockDevice& volume, std::span<uint8> scratch, FileSystemType& type) {
		uint32 blockSize = volume.GetBlockSize();
		if (blockSize < 512) {
			type = FileSystemType::unknown;
			return ResultStatus::notSupported;
		}

		if (scratch.size() < blockSize) {
			type = FileSystemType::unknown;
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = volume.Read(0, scratch.first(blockSize));
		if (status != ResultStatus::ok) {
			type = FileSystemType::unknown;
			return status;
		}

		std::span<const uint8> sector = scratch.first(blockSize);
		uint64 volumeBytes = static_cast<uint64>(blockSize) * volume.GetBlockCount();
		type = Run<Probes...>(sector, volumeBytes);
		return ResultStatus::ok;
	}


private:
	template<typename First, typename... Rest>
	static FileSystemType Run(std::span<const uint8> sector, uint64 volumeBytes) {
		FileSystemType type = First::Probe(sector, volumeBytes);
		if constexpr (sizeof...(Rest) > 0) {
			if (type == FileSystemType::unknown) {
				return Run<Rest...>(sector, volumeBytes);
			}
		}

		return type;
	}
};
