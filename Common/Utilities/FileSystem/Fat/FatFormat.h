#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Fat/FatInternal.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// The FAT formatter: writes an empty FAT12, FAT16 or FAT32 volume onto a block device, from Microsoft's FAT32 File System Specification,
// version 1.03. The device block is the sector, so the block size must be a power of two from 512 to 4096.
//
// The volume holds the boot sector with its BPB, the FAT copies with their reserved entries and every other entry zero, an empty root
// directory (the fixed root of FAT12 and FAT16, or the root cluster of FAT32), and a volume label entry when a label is given. FAT32 adds
// the FSInfo sector, and the backup boot sector and FSInfo sector after the reserved sectors. The formatter is a static function, not a
// virtual of IFileSystem, so a build that only mounts never links it. FatFileSystem::Format and Volume::Format call it.
//
// The type and the cluster size come from the device's block count. Cluster sizes are tried from 1 sector up to 128 sectors, and at each
// size the requested types are tried in the order FAT12, FAT16, FAT32. The first choice whose cluster count lies in the safe range of its
// type is used. The safe range keeps ClusterMargin (16) clusters from each boundary of the type rule (4085 and 65525), so another driver
// that counts a little differently agrees on the type. The volume takes the most clusters the device holds at that size, and the BPB's
// total sector count ends at the last cluster, so a mount counts exactly the clusters written. The minimum counts are 16 for FAT12,
// 4101 for FAT16 and 65541 for FAT32. A device below the minimum of every choice, or above the maximum of the requested type at every
// cluster size, is refused.
//
// The volume label is at most 11 characters of the 8.3 set: upper-case letters, digits, space and the symbols of the FAT short name.
// Lower-case letters are upper-cased. The serial number is the caller's, since the formatter has no clock or random source.
//
// Errors: invalidParameter for an option the formatter refuses (a block size, a fat copy count, a root entry count, a label, a cluster
// size, a device that fits no choice). A device that refuses a write returns its own error, and the volume is then partly written: the
// caller formats again.
//
//   FatFormatOptions options;
//   options.volumeLabel = "DATA";
//   ResultStatus status = FatFileSystem<>::Format(disk, options);
enum class FatFormatType : uint8 {
	automatic,
	fat12,
	fat16,
	fat32,
};


struct FatFormatOptions {
	// The FAT type, or automatic for the rule of the cluster count.
	FatFormatType type = FatFormatType::automatic;
	// Sectors per cluster: 0 for the smallest size that gives a safe count, or a power of two from 1 to 128.
	uint32 sectorsPerCluster = 0;
	// The FAT copies: 1 or 2.
	uint32 fatCopies = 2;
	// The entries of the fixed root directory of FAT12 and FAT16: a multiple of the entries in a sector, at most 65535. FAT32 has no
	// fixed root and ignores the value, but it is still checked.
	uint32 rootEntries = 512;
	// The volume label, at most 11 characters of the 8.3 set. Empty for no label, which writes the label "NO NAME" in the boot sector.
	std::string_view volumeLabel{};
	// The volume serial number, written to the boot sector.
	uint32 volumeSerialNumber = 0;
};


class FatFormat {
public:
	static constexpr uint32 MaxSectorBytes = 4096;
	static constexpr uint32 MinSectorBytes = 512;
	static constexpr uint32 MaxSectorsPerCluster = 128;
	static constexpr uint32 MaxRootEntries = 65535;
	static constexpr uint32 LabelBytes = 11;
	static constexpr uint32 ClusterMargin = 16;
	static constexpr uint32 MinimumFat12Clusters = 16;
	static constexpr uint32 MinimumFat16Clusters = FatInternal::MinFat16Clusters + ClusterMargin;
	static constexpr uint32 MinimumFat32Clusters = FatInternal::MinFat32Clusters + ClusterMargin;
	static constexpr uint32 MaximumFat12Clusters = FatInternal::MinFat16Clusters - ClusterMargin;
	static constexpr uint32 MaximumFat16Clusters = FatInternal::MinFat32Clusters - ClusterMargin;
	static constexpr uint32 MaximumFat32Clusters = FatInternal::MaxFat32Clusters;


public:
	// Writes an empty volume of the options' type onto device. ok; invalidParameter for an option or a device the formatter refuses; or
	// the device's own error.
	static ResultStatus Format(IBlockDevice& device, const FatFormatOptions& options) {
		uint32 sectorBytes = device.GetBlockSize();
		if (sectorBytes < MinSectorBytes || sectorBytes > MaxSectorBytes || !IsPowerOfTwo(sectorBytes)) {
			return ResultStatus::invalidParameter;
		}

		if (options.fatCopies != 1 && options.fatCopies != 2) {
			return ResultStatus::invalidParameter;
		}

		if (options.rootEntries == 0 || options.rootEntries > MaxRootEntries || (options.rootEntries * FatInternal::EntryBytes) % sectorBytes != 0) {
			return ResultStatus::invalidParameter;
		}

		// A volume without a label names itself NO NAME in the boot sector, as Windows does, and has no label entry in the root.
		std::array<char, LabelBytes> label{};
		std::string_view bootLabel = options.volumeLabel.empty() ? std::string_view("NO NAME") : options.volumeLabel;
		if (!ParseLabel(bootLabel, label)) {
			return ResultStatus::invalidParameter;
		}

		FatInternal::Layout layout;
		if (!Plan(device.GetBlockCount(), sectorBytes, options, layout)) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = WriteVolume(device, layout, label, !options.volumeLabel.empty(), options.volumeSerialNumber);
		if (status != ResultStatus::ok) {
			return status;
		}

		return device.Sync();
	}


private:
	static constexpr uint32 Fat12Bits = 12;
	static constexpr uint32 Fat16Bits = 16;
	static constexpr uint32 Fat32Bits = 32;


	static bool IsPowerOfTwo(uint32 value) {
		return value != 0 && (value & (value - 1)) == 0;
	}


	static uint32 ShiftOf(uint32 powerOfTwo) {
		uint32 shift = 0;
		while ((1U << shift) < powerOfTwo) {
			shift++;
		}

		return shift;
	}


	static bool IsLabelCharacter(char value) {
		if ((value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9')) {
			return true;
		}

		return std::string_view("!#$%&'()-@^_`{}~ ").find(value) != std::string_view::npos;
	}


	// The 11 label bytes, upper-cased and space-padded. False when the label is longer than 11 bytes or holds a character outside the set.
	static bool ParseLabel(std::string_view text, std::array<char, LabelBytes>& label) {
		label.fill(' ');
		if (text.size() > LabelBytes) {
			return false;
		}

		for (std::size_t index = 0; index < text.size(); index++) {
			char value = text[index];
			if (value >= 'a' && value <= 'z') {
				value = static_cast<char>(value - 'a' + 'A');
			}

			if (!IsLabelCharacter(value)) {
				return false;
			}

			label[index] = value;
		}

		return true;
	}


	static uint32 EntryBits(FileSystemType type) {
		return type == FileSystemType::fat12 ? Fat12Bits : type == FileSystemType::fat16 ? Fat16Bits : Fat32Bits;
	}


	static uint32 ReservedSectorsOf(FileSystemType type) {
		return type == FileSystemType::fat32 ? FatInternal::Fat32ReservedSectors : FatInternal::Fat1216ReservedSectors;
	}


	static uint32 RootEntriesOf(FileSystemType type, uint32 rootEntries) {
		return type == FileSystemType::fat32 ? 0 : rootEntries;
	}


	// The reserved entries 0 and 1 of the type, with the media byte in entry 0.
	static uint32 MediaEntryOf(FileSystemType type) {
		uint32 high = type == FileSystemType::fat12 ? FatInternal::Fat12MediaEntry : type == FileSystemType::fat16 ? FatInternal::Fat16MediaEntry : FatInternal::Fat32MediaEntry;
		return high | FatInternal::MediaFixedDisk;
	}


	static uint32 CleanEntryOf(FileSystemType type) {
		return type == FileSystemType::fat12 ? FatInternal::Fat12CleanEntry : type == FileSystemType::fat16 ? FatInternal::Fat16CleanEntry : FatInternal::Fat32CleanEntry;
	}


	// The sectors of one FAT that hold clusterCount + 2 entries of the type's width, rounded up to whole sectors.
	static uint64 FatSectorsFor(FileSystemType type, uint32 sectorBytes, uint64 clusterCount) {
		uint64 bits = (clusterCount + 2) * EntryBits(type);
		uint64 bytes = (bits + 7) / 8;
		return (bytes + sectorBytes - 1) / sectorBytes;
	}


	// The sectors before the data area: the reserved sectors, every FAT copy, and the fixed root directory.
	static uint64 OverheadFor(FileSystemType type, uint32 fatCopies, uint32 rootEntries, uint32 sectorBytes, uint64 clusterCount) {
		uint64 rootSectors = (static_cast<uint64>(RootEntriesOf(type, rootEntries)) * FatInternal::EntryBytes + sectorBytes - 1) / sectorBytes;
		return ReservedSectorsOf(type) + fatCopies * FatSectorsFor(type, sectorBytes, clusterCount) + rootSectors;
	}


	// The largest cluster count whose volume fits the device at clusterSectors per cluster, or zero when not even an empty volume fits.
	// Fitting is monotone in the count, so a binary search finds the largest one.
	static uint32 LargestFittingCount(FileSystemType type, const FatFormatOptions& options, uint32 sectorBytes, uint32 blockCount, uint32 clusterSectors) {
		uint64 low = 0;
		uint64 high = blockCount / clusterSectors;
		if (OverheadFor(type, options.fatCopies, options.rootEntries, sectorBytes, low) > blockCount) {
			return 0;
		}

		while (low < high) {
			uint64 middle = (low + high + 1) / 2;
			uint64 total = OverheadFor(type, options.fatCopies, options.rootEntries, sectorBytes, middle) + middle * clusterSectors;
			if (total <= blockCount) {
				low = middle;
			} else {
				high = middle - 1;
			}
		}

		return static_cast<uint32>(low);
	}


	// Whether a count is in the safe range of the type: at least the minimum of the type, and ClusterMargin from each boundary.
	static bool IsSafeCount(FileSystemType type, uint32 clusterCount) {
		if (type == FileSystemType::fat12) {
			return clusterCount >= MinimumFat12Clusters && clusterCount <= MaximumFat12Clusters;
		}

		if (type == FileSystemType::fat16) {
			return clusterCount >= MinimumFat16Clusters && clusterCount <= MaximumFat16Clusters;
		}

		return clusterCount >= MinimumFat32Clusters && clusterCount <= MaximumFat32Clusters;
	}


	static bool IsRequested(FatFormatType requested, FileSystemType type) {
		if (requested == FatFormatType::automatic) {
			return true;
		}

		return (requested == FatFormatType::fat12 && type == FileSystemType::fat12) || (requested == FatFormatType::fat16 && type == FileSystemType::fat16) || (requested == FatFormatType::fat32 && type == FileSystemType::fat32);
	}


	// Chooses the cluster size and the type, and fills layout. False when no choice gives a safe count.
	static bool Plan(uint32 blockCount, uint32 sectorBytes, const FatFormatOptions& options, FatInternal::Layout& layout) {
		if (options.sectorsPerCluster != 0 && (!IsPowerOfTwo(options.sectorsPerCluster) || options.sectorsPerCluster > MaxSectorsPerCluster)) {
			return false;
		}

		uint32 smallest = options.sectorsPerCluster == 0 ? 1 : options.sectorsPerCluster;
		uint32 largest = options.sectorsPerCluster == 0 ? MaxSectorsPerCluster : options.sectorsPerCluster;
		std::array<FileSystemType, 3> candidates = {FileSystemType::fat12, FileSystemType::fat16, FileSystemType::fat32};
		for (uint32 clusterSectors = smallest; clusterSectors <= largest; clusterSectors *= 2) {
			for (FileSystemType type : candidates) {
				if (!IsRequested(options.type, type)) {
					continue;
				}

				uint32 clusterCount = LargestFittingCount(type, options, sectorBytes, blockCount, clusterSectors);
				if (IsSafeCount(type, clusterCount)) {
					MakeLayout(type, options, sectorBytes, clusterSectors, clusterCount, layout);
					return true;
				}
			}
		}

		return false;
	}


	static void MakeLayout(FileSystemType type, const FatFormatOptions& options, uint32 sectorBytes, uint32 clusterSectors, uint32 clusterCount, FatInternal::Layout& layout) {
		layout.type = type;
		layout.bytesPerSector = sectorBytes;
		layout.sectorsPerCluster = clusterSectors;
		layout.spcShift = ShiftOf(clusterSectors);
		layout.reservedSectors = ReservedSectorsOf(type);
		layout.fatCount = options.fatCopies;
		layout.rootEntries = RootEntriesOf(type, options.rootEntries);
		layout.rootDirSectors = static_cast<uint32>((static_cast<uint64>(layout.rootEntries) * FatInternal::EntryBytes + sectorBytes - 1) / sectorBytes);
		layout.fatSectors = static_cast<uint32>(FatSectorsFor(type, sectorBytes, clusterCount));
		layout.firstDataSector = layout.reservedSectors + layout.fatCount * layout.fatSectors + layout.rootDirSectors;
		layout.clusterCount = clusterCount;
		layout.totalSectors = layout.firstDataSector + clusterCount * clusterSectors;
		layout.rootCluster = type == FileSystemType::fat32 ? FatInternal::Fat32RootCluster : 0;
	}


	// Writes a FAT entry of the type into a FAT sector. A FAT12 entry is 12 bits, so two entries share three bytes.
	static void StoreFatEntry(std::span<uint8> sector, FileSystemType type, uint32 index, uint32 value) {
		if (type == FileSystemType::fat32) {
			ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, index * FatInternal::FatEntryBytes32, value);
			return;
		}

		if (type == FileSystemType::fat16) {
			ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, index * FatInternal::FatEntryBytes16, static_cast<uint16>(value));
			return;
		}

		std::size_t offset = index + index / 2;
		if (index % 2 == 0) {
			sector[offset] = static_cast<uint8>(value & 0xFF);
			sector[offset + 1] = static_cast<uint8>((sector[offset + 1] & 0xF0) | ((value >> 8) & 0x0F));
		} else {
			sector[offset] = static_cast<uint8>((sector[offset] & 0x0F) | ((value & 0x0F) << 4));
			sector[offset + 1] = static_cast<uint8>((value >> 4) & 0xFF);
		}
	}


	static void PutText(std::span<uint8> sector, uint32 offset, std::string_view text) {
		for (std::size_t index = 0; index < text.size(); index++) {
			sector[offset + index] = static_cast<uint8>(text[index]);
		}
	}


	static std::string_view FileSystemName(FileSystemType type) {
		return type == FileSystemType::fat12 ? "FAT12   " : type == FileSystemType::fat16 ? "FAT16   " : "FAT32   ";
	}


	// The boot sector with its BPB, in a zeroed sector. The boot code is empty: the volume is data, not a bootable system.
	static void BuildBootSector(std::span<uint8> sector, const FatInternal::Layout& layout, const std::array<char, LabelBytes>& label, uint32 serialNumber) {
		sector[FatInternal::BootJumpOffset] = 0xEB;
		sector[FatInternal::BootJumpOffset + 1] = 0x3C;
		sector[FatInternal::BootJumpOffset + 2] = 0x90;
		PutText(sector, FatInternal::OemNameOffset, "MSWIN4.1");
		ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::BytesPerSectorOffset, static_cast<uint16>(layout.bytesPerSector));
		sector[FatInternal::SectorsPerClusterOffset] = static_cast<uint8>(layout.sectorsPerCluster);
		ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::ReservedSectorsOffset, static_cast<uint16>(layout.reservedSectors));
		sector[FatInternal::FatCountOffset] = static_cast<uint8>(layout.fatCount);
		ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::RootEntriesOffset, static_cast<uint16>(layout.rootEntries));

		// FAT12 and FAT16 hold a total below 65536 sectors in the 16-bit field; a larger total, and every FAT32 total, is in the 32-bit field.
		bool totalIn16Bits = layout.type != FileSystemType::fat32 && layout.totalSectors < 0x10000;
		uint16 total16 = totalIn16Bits ? static_cast<uint16>(layout.totalSectors) : static_cast<uint16>(0);
		ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::TotalSectors16Offset, total16);
		sector[FatInternal::MediaOffset] = FatInternal::MediaFixedDisk;
		ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::SectorsPerTrackOffset, FatInternal::BpbSectorsPerTrack);
		ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::HeadCountOffset, FatInternal::BpbHeadCount);
		ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::HiddenSectorsOffset, 0);

		uint32 extendedOffset = FatInternal::Fat1216ExtendedOffset;
		if (layout.type == FileSystemType::fat32) {
			extendedOffset = FatInternal::Fat32ExtendedOffset;
			ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::TotalSectors32Offset, layout.totalSectors);
			ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::Fat32FatSizeOffset, layout.fatSectors);
			ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::Fat32FlagsOffset, static_cast<uint16>(FatInternal::Fat32Flags));
			ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::Fat32VersionOffset, static_cast<uint16>(FatInternal::Fat32Version));
			ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::Fat32RootClusterOffset, FatInternal::Fat32RootCluster);
			ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::Fat32FsInfoOffset, static_cast<uint16>(FatInternal::Fat32FsInfoSector));
			ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::Fat32BackupBootOffset, static_cast<uint16>(FatInternal::Fat32BackupBootSector));
		} else {
			uint32 total32 = totalIn16Bits ? static_cast<uint32>(0) : layout.totalSectors;
			ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::TotalSectors32Offset, total32);
			ByteOrderCodec::Put<uint16, ByteOrder::little>(sector, FatInternal::FatSize16Offset, static_cast<uint16>(layout.fatSectors));
		}

		sector[extendedOffset + FatInternal::ExtendedDriveNumberOffset] = FatInternal::DefaultDriveNumber;
		sector[extendedOffset + FatInternal::ExtendedBootSignatureOffset] = FatInternal::ExtendedBootSignature;
		ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, extendedOffset + FatInternal::ExtendedVolumeIdOffset, serialNumber);
		PutText(sector, extendedOffset + FatInternal::ExtendedVolumeLabelOffset, std::string_view(label.data(), LabelBytes));
		PutText(sector, extendedOffset + FatInternal::ExtendedFileSystemTypeOffset, FileSystemName(layout.type));
		sector[FatInternal::BootSectorSignatureOffset] = FatInternal::BootSignatureByte0;
		sector[FatInternal::BootSectorSignatureOffset + 1] = FatInternal::BootSignatureByte1;
	}


	// The FSInfo sector of FAT32: the true free count and the next free cluster, so the hints match the volume the formatter wrote.
	static void BuildFsInfoSector(std::span<uint8> sector, const FatInternal::Layout& layout) {
		ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::FsInfoLeadSignatureOffset, FatInternal::FsInfoLeadSignature);
		ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::FsInfoStructureSignatureOffset, FatInternal::FsInfoStructureSignature);
		ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::FsInfoFreeCountOffset, layout.clusterCount - 1);
		ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::FsInfoNextFreeOffset, FatInternal::Fat32RootCluster + 1);
		ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::FsInfoTrailSignatureOffset, FatInternal::FsInfoTrailSignature);
	}


	// The one-entry label of the root directory: the name, the volume label attribute, and the fixed stamp.
	static void BuildLabelEntry(std::span<uint8> sector, const std::array<char, LabelBytes>& label) {
		FatInternal::DirEntry entry;
		for (std::size_t index = 0; index < LabelBytes; index++) {
			entry.name[index] = static_cast<uint8>(label[index]);
		}

		entry.attributes = FatInternal::AttrVolumeLabel;
		FatInternal::StoreEntry(sector, entry);
	}


	// Writes every sector of the volume. Every sector before the data area, and the root cluster of FAT32, is zeroed first; then the boot
	// sector, the FSInfo sectors, the first sector of each FAT copy, and the label entry are written over the zeros.
	static ResultStatus WriteVolume(IBlockDevice& device, const FatInternal::Layout& layout, const std::array<char, LabelBytes>& label, bool hasLabel, uint32 serialNumber) {
		std::array<uint8, MaxSectorBytes> buffer{};
		std::span<uint8> sector(buffer.data(), layout.bytesPerSector);
		std::span<const uint8> image(buffer.data(), layout.bytesPerSector);
		bool fat32 = layout.type == FileSystemType::fat32;

		uint32 zeroedSectors = layout.firstDataSector + (fat32 ? layout.sectorsPerCluster : 0);
		for (uint32 index = 0; index < zeroedSectors; index++) {
			ResultStatus status = device.Write(index, image);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		buffer.fill(0);
		BuildBootSector(sector, layout, label, serialNumber);
		ResultStatus status = device.Write(0, image);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (fat32) {
			buffer.fill(0);
			BuildFsInfoSector(sector, layout);
			status = device.Write(FatInternal::Fat32FsInfoSector, image);
			if (status != ResultStatus::ok) {
				return status;
			}

			buffer.fill(0);
			BuildBootSector(sector, layout, label, serialNumber);
			status = device.Write(FatInternal::Fat32BackupBootSector, image);
			if (status != ResultStatus::ok) {
				return status;
			}

			buffer.fill(0);
			BuildFsInfoSector(sector, layout);
			status = device.Write(FatInternal::Fat32BackupFsInfoSector, image);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		for (uint32 copy = 0; copy < layout.fatCount; copy++) {
			buffer.fill(0);
			StoreFatEntry(sector, layout.type, 0, MediaEntryOf(layout.type));
			StoreFatEntry(sector, layout.type, 1, CleanEntryOf(layout.type));
			if (fat32) {
				StoreFatEntry(sector, layout.type, FatInternal::Fat32RootCluster, FatInternal::Fat32EndOfChainEntry);
			}

			status = device.Write(layout.reservedSectors + copy * layout.fatSectors, image);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (hasLabel) {
			buffer.fill(0);
			BuildLabelEntry(sector, label);
			uint32 rootSector = fat32 ? layout.DataSector(FatInternal::Fat32RootCluster, 0) : layout.RootSector();
			status = device.Write(rootSector, image);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}
};
