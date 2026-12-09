// Test of the listing decoder of vubcheck: the entries of a directory listing (VUB::DirectorySource's format) are decoded, the packed times are
// written as dates, one line per entry is formatted, and a name is found without regard to case.
#include "../src/Listing.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>


namespace {
	int failures = 0;


	// The packed modified time of the FAT test images: 2020-01-01 00:00:00 (see the wiki's Tag table for the packing).
	constexpr std::uint32_t PackedTimeFatImage = 1344339968u;
	// The packed modified time of 2026-12-09 13:45:30.
	constexpr std::uint32_t PackedTime20261209 = 1569287599u;
	constexpr std::uint8_t FlagDirectory = 0x01;
	constexpr std::uint8_t FlagTruncated = 0x02;
	constexpr std::uint8_t FlagHasTime = 0x04;


	void Expect(bool condition, const char* what) {
		if (!condition) {
			failures++;
			std::printf("FAIL: %s\n", what);
		}
	}


	// Appends one entry as the listing writes it: flags(1), size(4), time(4), name length(2), name, all little-endian except the name.
	void AppendEntry(std::vector<std::uint8_t>& bytes, std::uint8_t flags, std::uint32_t size, std::uint32_t time, const std::string& name) {
		bytes.push_back(flags);
		for (std::uint32_t shift = 0; shift < 32; shift += 8) {
			bytes.push_back(static_cast<std::uint8_t>((size >> shift) & 0xFFu));
		}

		for (std::uint32_t shift = 0; shift < 32; shift += 8) {
			bytes.push_back(static_cast<std::uint8_t>((time >> shift) & 0xFFu));
		}

		bytes.push_back(static_cast<std::uint8_t>(name.size() & 0xFFu));
		bytes.push_back(static_cast<std::uint8_t>((name.size() >> 8) & 0xFFu));
		for (char letter : name) {
			bytes.push_back(static_cast<std::uint8_t>(letter));
		}
	}


	// Two entries, a file with a time and a directory with a time: the names, the kinds, the sizes and the times are those written.
	void TestDecodesEntries() {
		std::vector<std::uint8_t> bytes;
		AppendEntry(bytes, FlagHasTime, 3, PackedTimeFatImage, "ALPHA.BIN");
		AppendEntry(bytes, static_cast<std::uint8_t>(FlagDirectory | FlagHasTime), 0, PackedTimeFatImage, "SUB");
		std::vector<VubBoard::ListingEntry> entries;
		Expect(VubBoard::DecodeListing(bytes, entries), "two entries decode");
		Expect(entries.size() == 2, "two entries are two");
		if (entries.size() == 2) {
			Expect(entries[0].name == "ALPHA.BIN", "first name");
			Expect(!entries[0].directory && entries[0].hasTime && !entries[0].truncated, "first flags");
			Expect(entries[0].size == 3, "first size");
			Expect(entries[0].packedTime == PackedTimeFatImage, "first time");
			Expect(entries[1].name == "SUB", "second name");
			Expect(entries[1].directory && entries[1].hasTime, "second flags");
		}
	}


	// A name cut by the device carries the truncated flag, and its cut name is kept as it is.
	void TestDecodesTruncatedName() {
		std::vector<std::uint8_t> bytes;
		AppendEntry(bytes, static_cast<std::uint8_t>(FlagTruncated), 5, 0, "ABCDEFGH");
		std::vector<VubBoard::ListingEntry> entries;
		Expect(VubBoard::DecodeListing(bytes, entries), "a truncated entry decodes");
		Expect(entries.size() == 1 && entries[0].truncated && entries[0].name == "ABCDEFGH", "the truncated flag and the name");
		Expect(entries.size() == 1 && !entries[0].hasTime, "no time without the flag");
	}


	// A listing that ends inside an entry is refused, and so is an entry whose name is cut short.
	void TestRefusesCutEntry() {
		std::vector<std::uint8_t> bytes;
		AppendEntry(bytes, FlagHasTime, 3, PackedTimeFatImage, "ALPHA.BIN");
		std::vector<std::uint8_t> cut(bytes.begin(), bytes.end() - 1);
		std::vector<VubBoard::ListingEntry> entries;
		Expect(!VubBoard::DecodeListing(cut, entries), "a name cut short is refused");
		std::vector<std::uint8_t> header(bytes.begin(), bytes.begin() + 5);
		Expect(!VubBoard::DecodeListing(header, entries), "a header cut short is refused");
	}


	// An empty listing is a listing of no entries.
	void TestDecodesEmptyListing() {
		std::vector<std::uint8_t> bytes;
		std::vector<VubBoard::ListingEntry> entries;
		Expect(VubBoard::DecodeListing(bytes, entries), "an empty listing decodes");
		Expect(entries.empty(), "an empty listing has no entries");
	}


	// The packed times become dates: the FAT test image's date, and a date of 2026 with its seconds.
	void TestFormatsPackedTime() {
		Expect(VubBoard::FormatPackedTime(PackedTimeFatImage) == "2020-01-01 00:00:00", "the FAT image's date");
		Expect(VubBoard::FormatPackedTime(PackedTime20261209) == "2026-12-09 13:45:30", "a date with its time");
	}


	// A file line: the kind, the size in ten columns, the time in nineteen, and the name.
	void TestFormatsFileLine() {
		VubBoard::ListingEntry entry;
		entry.directory = false;
		entry.hasTime = true;
		entry.size = 3;
		entry.packedTime = PackedTimeFatImage;
		entry.name = "ALPHA.BIN";
		std::string expected = std::string("-") + " " + std::string(9, ' ') + "3" + " 2020-01-01 00:00:00 ALPHA.BIN";
		Expect(VubBoard::FormatListingLine(entry) == expected, "the file line");
	}


	// A directory without a time has a dash in the time column, padded to the column's width, and no tilde.
	void TestFormatsDirectoryLineWithoutTime() {
		VubBoard::ListingEntry entry;
		entry.directory = true;
		entry.hasTime = false;
		entry.size = 0;
		entry.name = "SUB";
		std::string timeColumn = std::string("-") + std::string(18, ' ');
		std::string expected = std::string("d") + " " + std::string(9, ' ') + "0" + " " + timeColumn + " SUB";
		Expect(VubBoard::FormatListingLine(entry) == expected, "the directory line without a time");
	}


	// A cut name ends with a tilde, after the name.
	void TestFormatsTruncatedName() {
		VubBoard::ListingEntry entry;
		entry.directory = false;
		entry.hasTime = true;
		entry.truncated = true;
		entry.size = 5;
		entry.packedTime = PackedTimeFatImage;
		entry.name = "ABCDEFGH";
		std::string expected = std::string("-") + " " + std::string(9, ' ') + "5" + " 2020-01-01 00:00:00 ABCDEFGH~";
		Expect(VubBoard::FormatListingLine(entry) == expected, "the cut name's line ends with a tilde");
	}


	// A name is found without regard to case, and a name that is not listed is not found.
	void TestFindsNameIgnoringCase() {
		std::vector<std::uint8_t> bytes;
		AppendEntry(bytes, FlagHasTime, 3, PackedTimeFatImage, "ALPHA.BIN");
		AppendEntry(bytes, FlagHasTime, 1000, PackedTimeFatImage, "BETA.TXT");
		std::vector<VubBoard::ListingEntry> entries;
		Expect(VubBoard::DecodeListing(bytes, entries), "the listing decodes");
		const VubBoard::ListingEntry* found = VubBoard::FindListingEntry(entries, "alpha.bin");
		Expect(found != nullptr && found->name == "ALPHA.BIN", "a name in another case is found");
		Expect(VubBoard::FindListingEntry(entries, "GAMMA.BIN") == nullptr, "a name that is not listed is not found");
	}


	// The tag of an entry is the tag the device gives the file: the size XOR the packed time, or the size without a time.
	void TestTagOfEntry() {
		VubBoard::ListingEntry withTime;
		withTime.hasTime = true;
		withTime.size = 1234;
		withTime.packedTime = PackedTime20261209;
		Expect(VubBoard::ListingTag(withTime) == (1234u ^ PackedTime20261209), "the tag with a time");
		VubBoard::ListingEntry withoutTime;
		withoutTime.hasTime = false;
		withoutTime.size = 1234;
		withoutTime.packedTime = PackedTime20261209;
		Expect(VubBoard::ListingTag(withoutTime) == 1234u, "the tag without a time is the size");
	}
}


int main() {
	TestDecodesEntries();
	TestDecodesTruncatedName();
	TestRefusesCutEntry();
	TestDecodesEmptyListing();
	TestFormatsPackedTime();
	TestFormatsFileLine();
	TestFormatsDirectoryLineWithoutTime();
	TestFormatsTruncatedName();
	TestFindsNameIgnoringCase();
	TestTagOfEntry();
	if (failures != 0) {
		std::printf("TestListing: %d checks failed\n", failures);
		return 1;
	}

	std::printf("TestListing: all checks passed\n");
	return 0;
}
