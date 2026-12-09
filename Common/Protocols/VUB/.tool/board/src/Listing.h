#pragma once
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// The listing of a directory, as the device sends it for a list (VUB::DirectorySource, which is the wire format of the listing): the entries
// back to back, with no header. Each entry is:
//
//   flags(1)  bit 0 directory, bit 1 name truncated, bit 2 has modified time
//   size(4)   little-endian; 0xFFFFFFFF is 4 GiB or more
//   time(4)   the packed DOS time, little-endian; 0 without a time
//   length(2) the length of the name, little-endian
//   name      the bytes of the name
//
// The decoder and the lines of vubcheck's --list are here, so the offline test checks them without a device.
namespace VubBoard {
	// One entry of a listing.
	struct ListingEntry {
		bool directory = false;
		bool hasTime = false;
		bool truncated = false;
		uint32 size = 0;
		uint32 packedTime = 0;
		std::string name;
	};


	namespace ListingFormat {
		// The entry's fixed part: flags, size, time and the length of the name.
		constexpr std::size_t HeaderBytes = 11;
		constexpr uint8 FlagDirectory = 0x01;
		constexpr uint8 FlagTruncated = 0x02;
		constexpr uint8 FlagHasTime = 0x04;
		// The width of the size column of a line, and of the time column: a date is 19 characters.
		constexpr int SizeColumnWidth = 10;
		constexpr std::size_t TimeColumnWidth = 19;
	}


	inline uint32 ReadLittleEndian32(std::span<const uint8> bytes, std::size_t at) {
		return static_cast<uint32>(bytes[at]) | (static_cast<uint32>(bytes[at + 1]) << 8) | (static_cast<uint32>(bytes[at + 2]) << 16) |
			(static_cast<uint32>(bytes[at + 3]) << 24);
	}


	inline uint32 ReadLittleEndian16(std::span<const uint8> bytes, std::size_t at) {
		return static_cast<uint32>(bytes[at]) | (static_cast<uint32>(bytes[at + 1]) << 8);
	}


	// Reads the entries of a listing into entries, which is cleared first. False when the bytes end inside an entry: the listing is then not
	// complete, and its entries are not to be trusted.
	inline bool DecodeListing(std::span<const uint8> bytes, std::vector<ListingEntry>& entries) {
		entries.clear();
		std::size_t at = 0;
		while (at < bytes.size()) {
			if (bytes.size() - at < ListingFormat::HeaderBytes) {
				return false;
			}

			ListingEntry entry;
			const uint8 flags = bytes[at];
			entry.directory = (flags & ListingFormat::FlagDirectory) != 0;
			entry.truncated = (flags & ListingFormat::FlagTruncated) != 0;
			entry.hasTime = (flags & ListingFormat::FlagHasTime) != 0;
			entry.size = ReadLittleEndian32(bytes, at + 1);
			entry.packedTime = ReadLittleEndian32(bytes, at + 5);
			const std::size_t length = ReadLittleEndian16(bytes, at + 9);
			at += ListingFormat::HeaderBytes;
			if (bytes.size() - at < length) {
				return false;
			}

			entry.name.assign(reinterpret_cast<const char*>(bytes.data() + at), length);
			at += length;
			entries.push_back(entry);
		}

		return true;
	}


	// The packed DOS time as YYYY-MM-DD hh:mm:ss: the year from 1980 in 7 bits, the month in 4, the day in 5, the hour in 5, the minute in 6, and
	// the second divided by 2 in 5, from the most significant bit down (the packing of FileSystemSource::PackModifiedTime).
	inline std::string FormatPackedTime(uint32 packed) {
		const unsigned year = 1980u + (packed >> 25);
		const unsigned month = (packed >> 21) & 0x0Fu;
		const unsigned day = (packed >> 16) & 0x1Fu;
		const unsigned hour = (packed >> 11) & 0x1Fu;
		const unsigned minute = (packed >> 5) & 0x3Fu;
		const unsigned second = (packed & 0x1Fu) * 2u;
		char text[32] = {};
		std::snprintf(text, sizeof(text), "%04u-%02u-%02u %02u:%02u:%02u", year, month, day, hour, minute, second);
		return std::string(text);
	}


	// One line of the listing: the kind (d for a directory, - for a file), the size in its column, the time in its column (a dash without a
	// time), the name, and a tilde after a name the device cut.
	inline std::string FormatListingLine(const ListingEntry& entry) {
		std::string time = entry.hasTime ? FormatPackedTime(entry.packedTime) : std::string("-");
		time.resize(ListingFormat::TimeColumnWidth, ' ');
		char sizeText[32] = {};
		std::snprintf(sizeText, sizeof(sizeText), "%*llu", ListingFormat::SizeColumnWidth, static_cast<unsigned long long>(entry.size));
		std::string line = entry.directory ? "d" : "-";
		line += " ";
		line += sizeText;
		line += " ";
		line += time;
		line += " ";
		line += entry.name;
		if (entry.truncated) {
			line += "~";
		}

		return line;
	}


	// The tag of a file the device sends, as FileSystemSource gives it: the size XOR the packed time, or the size when the entry has no time.
	// A resumed get checks the tag of its file against this.
	inline uint32 ListingTag(const ListingEntry& entry) {
		return entry.hasTime ? (entry.size ^ entry.packedTime) : entry.size;
	}


	// The entry of the listing with the name, compared without regard to ASCII case (FAT names are case-insensitive). Null when no entry has it.
	inline const ListingEntry* FindListingEntry(const std::vector<ListingEntry>& entries, std::string_view name) {
		for (const ListingEntry& entry : entries) {
			if (entry.name.size() != name.size()) {
				continue;
			}

			bool same = true;
			for (std::size_t index = 0; index < name.size() && same; index++) {
				const char left = static_cast<char>(entry.name[index] >= 'a' && entry.name[index] <= 'z' ? entry.name[index] - 'a' + 'A' : entry.name[index]);
				const char right = static_cast<char>(name[index] >= 'a' && name[index] <= 'z' ? name[index] - 'a' + 'A' : name[index]);
				same = left == right;
			}

			if (same) {
				return &entry;
			}
		}

		return nullptr;
	}
}
