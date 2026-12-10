#pragma once
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Fat/FatInternal.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// The on-disk constants and the byte helpers of the exFAT module, from Microsoft's exFAT file system specification: the main boot
// sector (section 3.1), the boot checksum (section 3.4), the directory entry types (sections 6 and 7), the entry set checksum
// (section 6.3.3), the up-case table checksum (section 7.2.2), the name hash (section 7.6.4) and the timestamp (section 7.4.8).
// The helpers read bytes and never touch a device; the module owns the device access. The UTF-8 conversions are the FAT
// module's helpers, so the two modules share one text rule.

namespace ExFatInternal {


constexpr uint32 EntryBytes = 32;
constexpr uint32 BootChecksumSectors = 11;
constexpr uint32 BootChecksumSector = 11;
constexpr uint32 MinimumVolumeBytes = 0x00100000U;
constexpr uint32 MaxClusterCount = 0xFFFFFFF5U;
constexpr uint32 MaxDirectoryBytes = 0x10000000U;
constexpr uint32 MaxNameUnits = 255;
constexpr uint32 MaxLabelUnits = 11;
constexpr uint32 NameUnitsPerEntry = 15;
constexpr uint32 MaxNameEntries = 17;
constexpr uint32 MandatoryUpCaseUnits = 128;
constexpr uint32 MaxUpCaseUnits = 65536;
constexpr uint32 MaxUpCaseBytes = 2 * MaxUpCaseUnits;
constexpr uint32 MinimumUpCaseBytes = 2 * MandatoryUpCaseUnits;
constexpr uint32 FirstCluster = 2;
constexpr uint32 EndOfChain = 0xFFFFFFFFU;

constexpr uint8 AttrDirectory = 0x10;

constexpr uint8 EntryTypeBitmap = 0x81;
constexpr uint8 EntryTypeUpCase = 0x82;
constexpr uint8 EntryTypeVolumeLabel = 0x83;
constexpr uint8 EntryTypeFile = 0x85;
constexpr uint8 EntryTypeStream = 0xC0;
constexpr uint8 EntryTypeName = 0xC1;

constexpr uint8 EntryInUse = 0x80;
constexpr uint8 EntryCategory = 0x40;
constexpr uint8 EntryImportance = 0x20;
constexpr uint8 EntryCodeMask = 0x1F;

constexpr uint8 StreamAllocationPossible = 0x01;
constexpr uint8 StreamNoFatChain = 0x02;


// The fields of the main boot sector that the module reads (section 3.1, Table 4).
struct BootSector {
	uint16 revision = 0;
	uint16 volumeFlags = 0;
	uint64 volumeLength = 0;
	uint32 fatOffset = 0;
	uint32 fatLength = 0;
	uint32 clusterHeapOffset = 0;
	uint32 clusterCount = 0;
	uint32 rootFirstCluster = 0;
	uint8 bytesPerSectorShift = 0;
	uint8 sectorsPerClusterShift = 0;
	uint8 numberOfFats = 0;
	uint8 percentInUse = 0;
};


// Reads the boot sector fields. The bytes must hold the first 512 bytes of the boot sector, and the probe has checked them.
inline BootSector ParseBootSector(std::span<const uint8> sector) {
	BootSector boot;
	boot.volumeLength = ByteOrderCodec::Get<uint64, ByteOrder::little>(sector, 72);
	boot.fatOffset = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 80);
	boot.fatLength = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 84);
	boot.clusterHeapOffset = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 88);
	boot.clusterCount = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 92);
	boot.rootFirstCluster = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 96);
	boot.revision = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, 104);
	boot.volumeFlags = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, 106);
	boot.bytesPerSectorShift = sector[108];
	boot.sectorsPerClusterShift = sector[109];
	boot.numberOfFats = sector[110];
	boot.percentInUse = sector[112];
	return boot;
}


// One step of the boot checksum (section 3.4): a rotate right by one bit, then the byte added in 32 bits.
inline uint32 BootChecksumStep(uint32 checksum, uint8 value) {
	return ((checksum & 1U) != 0 ? 0x80000000U : 0U) + (checksum >> 1) + value;
}


// One step of the 16-bit sums of the entry set checksum (section 6.3.3) and the name hash (section 7.6.4).
inline uint16 RotateSum16Step(uint16 sum, uint8 value) {
	return static_cast<uint16>(((sum & 1U) != 0 ? 0x8000U : 0U) + (sum >> 1) + value);
}


// One step of the table checksum of the up-case table (section 7.2.2): the same rotate as the boot checksum.
inline uint32 TableChecksumStep(uint32 checksum, uint8 value) {
	return BootChecksumStep(checksum, value);
}



// The checksum of a directory entry set (section 6.3.3): every byte of the primary entry and its secondary entries, except the two
// bytes of the SetChecksum field itself. The bytes are given in order, with the primary entry first.
inline uint16 EntrySetChecksumStep(uint16 sum, std::span<const uint8> entry, bool isPrimary) {
	for (std::size_t index = 0; index < entry.size(); index++) {
		if (isPrimary && (index == 2 || index == 3)) {
			continue;
		}

		sum = RotateSum16Step(sum, entry[index]);
	}

	return sum;
}


// The hash of an up-cased file name (section 7.6.4): the bytes of the UTF-16 units, low byte first, run through the rotate sum.
inline uint16 NameHash(std::span<const uint16> upCasedUnits) {
	uint16 hash = 0;
	for (uint16 unit : upCasedUnits) {
		hash = RotateSum16Step(hash, static_cast<uint8>(unit & 0xFF));
		hash = RotateSum16Step(hash, static_cast<uint8>(unit >> 8));
	}

	return hash;
}


// The time of a timestamp field (section 7.4.8). It is false when the month or the day is outside the valid range.
inline bool FromTimestamp(uint32 timestamp, FileTime& time) {
	uint32 month = (timestamp >> 21) & 0x0FU;
	uint32 day = (timestamp >> 16) & 0x1FU;
	if (month < 1 || month > 12 || day < 1 || day > 31) {
		return false;
	}

	time.year = static_cast<uint16>(1980 + (timestamp >> 25));
	time.month = static_cast<uint8>(month);
	time.day = static_cast<uint8>(day);
	time.hour = static_cast<uint8>((timestamp >> 11) & 0x1FU);
	time.minute = static_cast<uint8>((timestamp >> 5) & 0x3FU);
	time.second = static_cast<uint8>((timestamp & 0x1FU) * 2);
	return true;
}


// The UTF-16 units of a path component, without a terminator. An invalid UTF-8 text is invalidParameter; a name of more than the
// units the span holds, which is the 255 units of a file name, is fileNameTooLong.
inline ResultStatus Utf8ToUnits(std::string_view text, std::span<uint16> units, uint32& count) {
	count = 0;
	std::size_t index = 0;
	while (index < text.size()) {
		uint32 codePoint = 0;
		if (!FatInternal::DecodeUtf8(text, index, codePoint) || codePoint > 0x10FFFFU) {
			return ResultStatus::invalidParameter;
		}

		if (codePoint < 0x10000U) {
			if (count + 1 > units.size()) {
				return ResultStatus::fileNameTooLong;
			}

			units[count] = static_cast<uint16>(codePoint);
			count++;
		} else {
			if (count + 2 > units.size()) {
				return ResultStatus::fileNameTooLong;
			}

			codePoint -= 0x10000U;
			units[count] = static_cast<uint16>(0xD800U + (codePoint >> 10));
			units[count + 1] = static_cast<uint16>(0xDC00U + (codePoint & 0x3FFU));
			count += 2;
		}
	}

	return ResultStatus::ok;
}


}
