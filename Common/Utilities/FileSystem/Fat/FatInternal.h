#pragma once
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// The on-disk structures and text helpers of the FAT module, from Microsoft's FAT32 File System Specification, version 1.03:
// the BPB layout, the FAT type determination, the 32-byte directory entry, the long-name entries and the short-name rules. The
// helpers read and write bytes and never touch a device; the module owns the device access.

namespace FatInternal {


constexpr uint32 MaxLongNameUnits = 255;
constexpr uint32 MaxLongNameEntries = 20;
constexpr uint32 ShortNameBytes = 11;
constexpr uint32 EntryBytes = 32;

constexpr uint8 AttrReadOnly = 0x01;
constexpr uint8 AttrHidden = 0x02;
constexpr uint8 AttrSystem = 0x04;
constexpr uint8 AttrVolumeLabel = 0x08;
constexpr uint8 AttrDirectory = 0x10;
constexpr uint8 AttrArchive = 0x20;
constexpr uint8 AttrLongName = 0x0F;

// The fixed modification stamp the module writes, because it has no clock: 2020-01-01, 00:00:00.
constexpr uint16 DefaultWriteDate = 0x5021;
constexpr uint16 DefaultWriteTime = 0;


// The boot sector, from "Boot Sector and BPB" of the FAT specification: the offsets of the BPB fields that every FAT type shares, then
// the fields that only FAT32 has, and the extended fields of FAT12 and FAT16 and of FAT32 (which start at different offsets).
constexpr uint32 BootSectorSignatureOffset = 510;
constexpr uint8 BootSignatureByte0 = 0x55;
constexpr uint8 BootSignatureByte1 = 0xAA;
constexpr uint32 BootJumpOffset = 0;
constexpr uint32 OemNameOffset = 3;
constexpr uint32 BytesPerSectorOffset = 11;
constexpr uint32 SectorsPerClusterOffset = 13;
constexpr uint32 ReservedSectorsOffset = 14;
constexpr uint32 FatCountOffset = 16;
constexpr uint32 RootEntriesOffset = 17;
constexpr uint32 TotalSectors16Offset = 19;
constexpr uint32 MediaOffset = 21;
constexpr uint32 FatSize16Offset = 22;
constexpr uint32 SectorsPerTrackOffset = 24;
constexpr uint32 HeadCountOffset = 26;
constexpr uint32 HiddenSectorsOffset = 28;
constexpr uint32 TotalSectors32Offset = 32;
constexpr uint32 Fat1216ExtendedOffset = 36;
constexpr uint32 Fat32FatSizeOffset = 36;
constexpr uint32 Fat32FlagsOffset = 40;
constexpr uint32 Fat32VersionOffset = 42;
constexpr uint32 Fat32RootClusterOffset = 44;
constexpr uint32 Fat32FsInfoOffset = 48;
constexpr uint32 Fat32BackupBootOffset = 50;
constexpr uint32 Fat32ExtendedOffset = 64;
// The offsets of the extended fields, relative to the start of the extended block.
constexpr uint32 ExtendedDriveNumberOffset = 0;
constexpr uint32 ExtendedBootSignatureOffset = 2;
constexpr uint32 ExtendedVolumeIdOffset = 3;
constexpr uint32 ExtendedVolumeLabelOffset = 7;
constexpr uint32 ExtendedFileSystemTypeOffset = 18;
constexpr uint8 DefaultDriveNumber = 0x80;
constexpr uint8 ExtendedBootSignature = 0x29;
constexpr uint8 MediaFixedDisk = 0xF8;
constexpr uint32 Fat1216ReservedSectors = 1;
constexpr uint32 Fat32ReservedSectors = 32;
constexpr uint32 Fat32FsInfoSector = 1;
constexpr uint32 Fat32BackupBootSector = 6;
constexpr uint32 Fat32BackupFsInfoSector = 7;
constexpr uint32 Fat32RootCluster = 2;
constexpr uint32 Fat32Flags = 0;
constexpr uint32 Fat32Version = 0;
constexpr uint16 BpbSectorsPerTrack = 63;
constexpr uint16 BpbHeadCount = 255;


// The FSInfo sector of FAT32, from "FSInfo Sector Structure" of the Microsoft FAT32 File System Specification: three signatures, then the
// free cluster count and the next free cluster, which are hints. The mount checks the signatures and takes the hints only when they
// are plausible; the module keeps the count up to date and writes it back, and the formatter writes the true values.
constexpr uint32 FsInfoLeadSignature = 0x41615252;
constexpr uint32 FsInfoStructureSignature = 0x61417272;
constexpr uint32 FsInfoTrailSignature = 0xAA550000;
constexpr uint32 FsInfoLeadSignatureOffset = 0;
constexpr uint32 FsInfoStructureSignatureOffset = 484;
constexpr uint32 FsInfoFreeCountOffset = 488;
constexpr uint32 FsInfoNextFreeOffset = 492;
constexpr uint32 FsInfoTrailSignatureOffset = 508;
// The free count and the next free cluster are hints. A free count of 0xFFFFFFFF means that the count is not known, so a writer
// that does not track it leaves that value; the FAT specification says the same of both fields.
constexpr uint32 FsInfoUnknown = 0xFFFFFFFF;


// The FAT entries of the reserved clusters 0 and 1, and the end-of-chain values, from "FAT Data Structure". Entry 0 holds the media
// byte in its low eight bits and ones above it; entry 1 holds the clean-shutdown and error bits, which the formatter sets to clean.
constexpr uint32 Fat12MediaEntry = 0xF00;
constexpr uint32 Fat16MediaEntry = 0xFF00;
constexpr uint32 Fat32MediaEntry = 0x0FFFFF00;
constexpr uint32 Fat12CleanEntry = 0xFFF;
constexpr uint32 Fat16CleanEntry = 0xFFFF;
constexpr uint32 Fat32CleanEntry = 0x0FFFFFFF;
constexpr uint32 Fat32EndOfChainEntry = 0x0FFFFFFF;
constexpr uint32 FatEntryBytes32 = 4;
constexpr uint32 FatEntryBytes16 = 2;


// The cluster count that names each FAT type, from "FAT Type Determination": fewer than 4085 clusters is FAT12, fewer than 65525 is
// FAT16, and anything more is FAT32. The cluster numbers of a volume run from 2 to count + 1, and the values from 0x0FFFFFF7 up are
// marks, so the largest FAT32 count is 0x0FFFFFF5.
constexpr uint32 MaxFat12Clusters = 4084;
constexpr uint32 MinFat16Clusters = 4085;
constexpr uint32 MaxFat16Clusters = 65524;
constexpr uint32 MinFat32Clusters = 65525;
constexpr uint32 MaxFat32Clusters = 0x0FFFFFF5;


struct Layout {
	FileSystemType type = FileSystemType::unknown;
	uint32 bytesPerSector = 0;
	uint32 sectorsPerCluster = 0;
	uint32 reservedSectors = 0;
	uint32 fatCount = 0;
	uint32 rootEntries = 0;
	uint32 fatSectors = 0;
	uint32 rootDirSectors = 0;
	uint32 totalSectors = 0;
	uint32 firstDataSector = 0;
	uint32 clusterCount = 0;
	uint32 rootCluster = 0;
	uint32 spcShift = 0;


	uint32 ClusterBytes() const {
		return bytesPerSector * sectorsPerCluster;
	}


	uint32 MaxCluster() const {
		return clusterCount + 1;
	}


	uint32 Mask() const {
		return type == FileSystemType::fat12 ? 0xFFF : type == FileSystemType::fat16 ? 0xFFFF : 0x0FFFFFFF;
	}


	uint32 EndOfChain() const {
		return type == FileSystemType::fat12 ? 0xFFF : type == FileSystemType::fat16 ? 0xFFFF : 0x0FFFFFFF;
	}


	bool IsEndOfChain(uint32 value) const {
		return value >= EndOfChain();
	}


	bool IsBadCluster(uint32 value) const {
		return value == (type == FileSystemType::fat12 ? 0xFF7 : type == FileSystemType::fat16 ? 0xFFF7 : 0x0FFFFFF7);
	}


	bool IsFat32() const {
		return type == FileSystemType::fat32;
	}


	uint32 RootSector() const {
		return reservedSectors + fatCount * fatSectors;
	}


	// The sector of a cluster's data, in the volume. The mount checks that the last cluster's sector lies inside the volume,
	// so a bounded cluster and the power-of-two sectors per cluster give a 32-bit sum that cannot overflow.
	uint32 DataSector(uint32 cluster, uint32 sectorInCluster) const {
		return firstDataSector + ((cluster - 2) << spcShift) + sectorInCluster;
	}
};


// One 32-byte directory entry (FAT specification, "FAT Directory Structure").
struct DirEntry {
	std::array<uint8, 11> name{};
	uint8 attributes = 0;
	uint8 caseFlags = 0;
	uint16 writeTime = 0;
	uint16 writeDate = 0;
	uint16 firstClusterHigh = 0;
	uint16 firstClusterLow = 0;
	uint32 size = 0;


	bool IsEnd() const {
		return name[0] == 0x00;
	}


	bool IsDeleted() const {
		return name[0] == 0xE5;
	}


	bool IsLongName() const {
		return attributes == AttrLongName;
	}


	bool IsVolumeLabel() const {
		return (attributes & AttrVolumeLabel) != 0;
	}


	bool IsDirectory() const {
		return (attributes & AttrDirectory) != 0;
	}


	bool IsReadOnly() const {
		return (attributes & AttrReadOnly) != 0;
	}


	uint32 FirstCluster() const {
		return (static_cast<uint32>(firstClusterHigh) << 16) | firstClusterLow;
	}


	bool IsDot() const {
		if (name[0] != '.') {
			return false;
		}

		for (uint32 index = 1; index < ShortNameBytes; index++) {
			if (name[index] != ' ') {
				return false;
			}
		}

		return true;
	}


	bool IsDotDot() const {
		if (name[0] != '.' || name[1] != '.') {
			return false;
		}

		for (uint32 index = 2; index < ShortNameBytes; index++) {
			if (name[index] != ' ') {
				return false;
			}
		}

		return true;
	}
};


inline DirEntry ParseEntry(std::span<const uint8> bytes) {
	DirEntry entry;
	std::copy_n(bytes.begin(), ShortNameBytes, entry.name.begin());
	entry.attributes = bytes[11];
	entry.caseFlags = bytes[12];
	entry.writeTime = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 22);
	entry.writeDate = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 24);
	entry.firstClusterHigh = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 20);
	entry.firstClusterLow = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 26);
	entry.size = ByteOrderCodec::Get<uint32, ByteOrder::little>(bytes, 28);
	return entry;
}


inline void StoreEntry(std::span<uint8> bytes, const DirEntry& entry) {
	std::copy_n(entry.name.begin(), ShortNameBytes, bytes.begin());
	bytes[11] = entry.attributes;
	bytes[12] = entry.caseFlags;
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 14, 0);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 16, DefaultWriteDate);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 18, 0);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 20, entry.firstClusterHigh);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 22, entry.writeTime);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 24, entry.writeDate);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 26, entry.firstClusterLow);
	ByteOrderCodec::Put<uint32, ByteOrder::little>(bytes, 28, entry.size);
}


struct LongNameEntry {
	uint8 sequence = 0;
	uint8 checksum = 0;
	std::array<uint16, 13> characters{};
};


inline LongNameEntry ParseLongName(std::span<const uint8> bytes) {
	LongNameEntry entry;
	entry.sequence = bytes[0];
	entry.checksum = bytes[13];
	entry.characters[0] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 1);
	entry.characters[1] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 3);
	entry.characters[2] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 5);
	entry.characters[3] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 7);
	entry.characters[4] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 9);
	entry.characters[5] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 14);
	entry.characters[6] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 16);
	entry.characters[7] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 18);
	entry.characters[8] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 20);
	entry.characters[9] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 22);
	entry.characters[10] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 24);
	entry.characters[11] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 28);
	entry.characters[12] = ByteOrderCodec::Get<uint16, ByteOrder::little>(bytes, 30);
	return entry;
}


inline void StoreLongName(std::span<uint8> bytes, const LongNameEntry& entry) {
	bytes[0] = entry.sequence;
	bytes[11] = AttrLongName;
	bytes[12] = 0;
	bytes[13] = entry.checksum;
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 26, 0);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 1, entry.characters[0]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 3, entry.characters[1]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 5, entry.characters[2]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 7, entry.characters[3]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 9, entry.characters[4]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 14, entry.characters[5]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 16, entry.characters[6]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 18, entry.characters[7]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 20, entry.characters[8]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 22, entry.characters[9]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 24, entry.characters[10]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 28, entry.characters[11]);
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, 30, entry.characters[12]);
}


inline uint8 LongNameChecksum(std::span<const uint8> name) {
	uint8 sum = 0;
	for (uint32 index = 0; index < ShortNameBytes; index++) {
		sum = static_cast<uint8>(((sum & 1) << 7) + (sum >> 1) + name[index]);
	}

	return sum;
}


constexpr char FoldAscii(char value) {
	return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}


inline bool AsciiCaseEqual(std::string_view left, std::string_view right) {
	if (left.size() != right.size()) {
		return false;
	}

	for (std::size_t index = 0; index < left.size(); index++) {
		if (FoldAscii(left[index]) != FoldAscii(right[index])) {
			return false;
		}
	}

	return true;
}


// The display name of a short entry: 8.3, the case flags of the entry applied, trailing spaces removed.
inline uint32 FormatShortName(const DirEntry& entry, std::span<char> output) {
	std::array<char, 13> full{};
	std::size_t length = 0;
	std::size_t baseLength = 8;
	while (baseLength > 0 && entry.name[baseLength - 1] == ' ') {
		baseLength--;
	}

	for (std::size_t index = 0; index < baseLength; index++) {
		char value = static_cast<char>(entry.name[index]);
		if (index == 0 && entry.name[0] == 0x05) {
			value = static_cast<char>(0xE5);
		}

		if ((entry.caseFlags & 0x08) != 0) {
			value = FoldAscii(value);
		}

		full[length++] = value;
	}

	std::size_t extensionLength = 3;
	while (extensionLength > 0 && entry.name[8 + extensionLength - 1] == ' ') {
		extensionLength--;
	}

	if (extensionLength != 0) {
		full[length++] = '.';
		for (std::size_t index = 0; index < extensionLength; index++) {
			char value = static_cast<char>(entry.name[8 + index]);
			if ((entry.caseFlags & 0x10) != 0) {
				value = FoldAscii(value);
			}

			full[length++] = value;
		}
	}

	std::size_t count = output.empty() ? 0 : std::min(output.size() - 1, length);
	std::copy_n(full.begin(), count, output.begin());
	if (!output.empty()) {
		output[count] = 0;
	}

	return static_cast<uint32>(length);
}


// Decodes the character at index and moves index past it, and it is the one place the UTF-8 rule of the module is kept. It rejects
// the same sequences as Utf8::Validator: a truncated sequence, a bad lead or continuation byte, an overlong form (below 0x80, 0x800
// or 0x10000 for two, three or four bytes), an encoded surrogate (U+D800 to U+DFFF) and a code point above U+10FFFF. The lead bytes
// C0, C1 and F5 to F7 are caught by the overlong and the maximum checks. The rules are RFC 3629, section 3, and Unicode Table 3-7.
inline bool DecodeUtf8(std::string_view text, std::size_t& index, uint32& codePoint) {
	if (index >= text.size()) {
		return false;
	}

	uint8 first = static_cast<uint8>(text[index]);
	std::size_t length = 0;
	if (first < 0x80) {
		codePoint = first;
		length = 1;
	} else if ((first & 0xE0) == 0xC0) {
		codePoint = first & 0x1F;
		length = 2;
	} else if ((first & 0xF0) == 0xE0) {
		codePoint = first & 0x0F;
		length = 3;
	} else if ((first & 0xF8) == 0xF0) {
		codePoint = first & 0x07;
		length = 4;
	} else {
		return false;
	}

	if (index + length > text.size()) {
		return false;
	}

	for (std::size_t part = 1; part < length; part++) {
		uint8 continuation = static_cast<uint8>(text[index + part]);
		if ((continuation & 0xC0) != 0x80) {
			return false;
		}

		codePoint = (codePoint << 6) | (continuation & 0x3F);
	}

	if (length == 2 && codePoint < 0x80U) {
		return false;
	}

	if (length == 3 && codePoint < 0x800U) {
		return false;
	}

	if (length == 4 && codePoint < 0x10000U) {
		return false;
	}

	if (codePoint >= 0xD800U && codePoint <= 0xDFFFU) {
		return false;
	}

	if (codePoint > 0x10FFFFU) {
		return false;
	}

	index += length;
	return true;
}


inline bool AppendUtf8(uint32 codePoint, std::span<char> output, std::size_t& written) {
	std::array<char, 4> bytes{};
	std::size_t length = 0;
	if (codePoint < 0x80) {
		bytes[0] = static_cast<char>(codePoint);
		length = 1;
	} else if (codePoint < 0x800) {
		bytes[0] = static_cast<char>(0xC0 | (codePoint >> 6));
		bytes[1] = static_cast<char>(0x80 | (codePoint & 0x3F));
		length = 2;
	} else if (codePoint < 0x10000) {
		bytes[0] = static_cast<char>(0xE0 | (codePoint >> 12));
		bytes[1] = static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
		bytes[2] = static_cast<char>(0x80 | (codePoint & 0x3F));
		length = 3;
	} else if (codePoint < 0x110000) {
		bytes[0] = static_cast<char>(0xF0 | (codePoint >> 18));
		bytes[1] = static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
		bytes[2] = static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
		bytes[3] = static_cast<char>(0x80 | (codePoint & 0x3F));
		length = 4;
	} else {
		return false;
	}

	if (written + length + 1 > output.size()) {
		return false;
	}

	std::copy_n(bytes.begin(), length, output.begin() + static_cast<std::ptrdiff_t>(written));
	written += length;
	output[written] = 0;
	return true;
}


// Converts UTF-16 units to UTF-8. Returns the full length in bytes; the output is NUL-terminated, and truncated says that the
// output was too small for the whole name.
inline uint32 Utf16ToUtf8(std::span<const uint16> units, std::span<char> output, bool& truncated) {
	truncated = false;
	if (output.empty()) {
		truncated = !units.empty();
		return 0;
	}

	output[0] = 0;
	std::size_t written = 0;
	uint32 fullLength = 0;
	for (std::size_t index = 0; index < units.size(); index++) {
		uint32 codePoint = units[index];
		if (codePoint >= 0xD800 && codePoint <= 0xDBFF) {
			if (index + 1 >= units.size() || units[index + 1] < 0xDC00 || units[index + 1] > 0xDFFF) {
				return 0;
			}

			codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (units[index + 1] - 0xDC00);
			index++;
		} else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF) {
			return 0;
		}

		std::array<char, 4> encoded{};
		std::size_t length = 0;
		if (codePoint < 0x80) {
			encoded[0] = static_cast<char>(codePoint);
			length = 1;
		} else if (codePoint < 0x800) {
			encoded[0] = static_cast<char>(0xC0 | (codePoint >> 6));
			encoded[1] = static_cast<char>(0x80 | (codePoint & 0x3F));
			length = 2;
		} else if (codePoint < 0x10000) {
			encoded[0] = static_cast<char>(0xE0 | (codePoint >> 12));
			encoded[1] = static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
			encoded[2] = static_cast<char>(0x80 | (codePoint & 0x3F));
			length = 3;
		} else {
			encoded[0] = static_cast<char>(0xF0 | (codePoint >> 18));
			encoded[1] = static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F));
			encoded[2] = static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F));
			encoded[3] = static_cast<char>(0x80 | (codePoint & 0x3F));
			length = 4;
		}

		fullLength += static_cast<uint32>(length);
		if (written + length + 1 <= output.size()) {
			std::copy_n(encoded.begin(), length, output.begin() + static_cast<std::ptrdiff_t>(written));
			written += length;
			output[written] = 0;
		} else {
			truncated = true;
		}
	}

	return fullLength;
}


// Converts UTF-8 to UTF-16 units without a terminator. DecodeUtf8 rejects a malformed sequence, which is invalidParameter; a name
// whose units do not fit the span is fileNameTooLong.
inline ResultStatus Utf8ToUtf16(std::string_view text, std::span<uint16> units, uint32& count) {
	count = 0;
	std::size_t index = 0;
	while (index < text.size()) {
		uint32 codePoint = 0;
		if (!DecodeUtf8(text, index, codePoint)) {
			return ResultStatus::invalidParameter;
		}

		if (codePoint < 0x10000) {
			if (count + 1 > units.size()) {
				return ResultStatus::fileNameTooLong;
			}

			units[count++] = static_cast<uint16>(codePoint);
		} else {
			if (count + 2 > units.size()) {
				return ResultStatus::fileNameTooLong;
			}

			codePoint -= 0x10000;
			units[count++] = static_cast<uint16>(0xD800 + (codePoint >> 10));
			units[count++] = static_cast<uint16>(0xDC00 + (codePoint & 0x3FF));
		}
	}

	return ResultStatus::ok;
}


inline bool HasDosDate(uint16 date) {
	uint32 month = (date >> 5) & 0x0F;
	uint32 day = date & 0x1F;
	return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}


inline FileTime FromDosDateTime(uint16 date, uint16 time) {
	FileTime result;
	result.year = static_cast<uint16>(1980 + (date >> 9));
	result.month = static_cast<uint8>((date >> 5) & 0x0F);
	result.day = static_cast<uint8>(date & 0x1F);
	result.hour = static_cast<uint8>(time >> 11);
	result.minute = static_cast<uint8>((time >> 5) & 0x3F);
	result.second = static_cast<uint8>((time & 0x1F) * 2);
	return result;
}
}
