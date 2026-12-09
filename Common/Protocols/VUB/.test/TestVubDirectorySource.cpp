#include "FileSystemDoubles.h"
#include "SimCheck.h"
#include <Protocols/VUB/Files/DirectorySource.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/.test/FatFixture.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

using namespace VUB;


// DirectorySource over a FAT module and over a scripted listing. The expected bytes are written by hand in the test (AppendListingEntry),
// so the tests check the format of the wiki, not the source against itself. The FAT image holds ALPHA.BIN (3 bytes), BETA.TXT (1000 bytes)
// and the directory SUB with GAMMA.BIN (5 bytes). A subdirectory lists its "." and ".." entries, which the source skips.


using Fat = FatFileSystem<512, 4, 2, 128, 256, true>;


std::vector<FatTest::EntrySpec> RootEntries() {
	return {
		FatTest::EntrySpec{"ALPHA.BIN", "", {0x61, 0x62, 0x63}, false, false, false, {}},
		FatTest::EntrySpec{"BETA.TXT", "", FilePattern(1000), false, false, false, {}},
		FatTest::EntrySpec{"SUB", "", {}, true, false, false, {FatTest::EntrySpec{"GAMMA.BIN", "", {1, 2, 3, 4, 5}, false, false, false, {}}}},
	};
}


// The listing of the root of RootEntries: three entries, each with the image's time, and the directory SUB with a size of 0.
std::vector<uint8> RootListing() {
	std::vector<uint8> listing;
	AppendListingEntry(listing, ListingFlagHasTime, 3, PackedTimeFatImage, "ALPHA.BIN");
	AppendListingEntry(listing, ListingFlagHasTime, 1000, PackedTimeFatImage, "BETA.TXT");
	AppendListingEntry(listing, static_cast<uint8>(ListingFlagDirectory | ListingFlagHasTime), 0, PackedTimeFatImage, "SUB");
	return listing;
}


// Reads the whole listing and every part of it, in order, at random offsets and backward; each read is compared with the expected bytes.
template<uint32 NameBytes>
void CheckListingReads(DirectorySource<NameBytes>& source, const std::vector<uint8>& expected) {
	std::vector<uint8> whole(expected.size());
	SIM_EXPECT(source.Read(0, std::span<uint8>(whole)) == ResultStatus::ok);
	SIM_EXPECT(whole == expected);

	std::vector<uint8> parts(expected.size());
	for (uint32 offset = 0; offset < expected.size(); offset += 5) {
		const uint32 length = std::min<uint32>(5, static_cast<uint32>(expected.size()) - offset);
		SIM_EXPECT(source.Read(offset, std::span<uint8>(parts.data() + offset, length)) == ResultStatus::ok);
	}

	SIM_EXPECT(parts == expected);

	uint32 state = 777u;
	for (uint32 round = 0; round < 200; round++) {
		const uint32 size = static_cast<uint32>(expected.size());
		const uint32 offset = NextRandom(state) % size;
		uint32 length = 1u + NextRandom(state) % 40u;
		if (offset + length > size) {
			length = size - offset;
		}

		std::vector<uint8> got(length);
		SIM_EXPECT(source.Read(offset, std::span<uint8>(got)) == ResultStatus::ok);
		SIM_EXPECT(std::equal(got.begin(), got.end(), expected.begin() + static_cast<std::ptrdiff_t>(offset)));
	}
}


// The root listing has the exact bytes of the format, and its size and CRC-32 match them; the tag is the CRC.
void TestRootListingHasTheExactBytes() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, RootEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	DirectorySource<256> source(fat);
	SIM_EXPECT(source.Open("/") == ResultStatus::ok);
	const std::vector<uint8> expected = RootListing();
	SIM_EXPECT(expected.size() == 53u);
	SIM_EXPECT(source.Size() == 53u);
	const uint32 crc = static_cast<uint32>(Checksum::Crc32IsoHdlc::Calculate(std::span<const uint8>(expected)));
	SIM_EXPECT(source.Crc32().IsOk());
	SIM_EXPECT(source.Crc32().Value() == crc);
	SIM_EXPECT(source.Tag() == crc);
	CheckListingReads(source, expected);
}


// The listing of a subdirectory skips "." and "..": only GAMMA.BIN is listed.
void TestSubdirectoryListingSkipsDots() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, RootEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	DirectorySource<256> source(fat);
	SIM_EXPECT(source.Open("/SUB") == ResultStatus::ok);
	std::vector<uint8> expected;
	AppendListingEntry(expected, ListingFlagHasTime, 5, PackedTimeFatImage, "GAMMA.BIN");
	SIM_EXPECT(source.Size() == static_cast<uint32>(expected.size()));
	CheckListingReads(source, expected);
}


// A name longer than NameBytes is cut to NameBytes and the truncated flag is set. The name of the entry is the cut name.
void TestLongNameIsCutAndFlagged() {
	std::vector<FatTest::EntrySpec> entries = {
		FatTest::EntrySpec{"REPORT~1.CSV", "ReportingDataset.csv", FilePattern(10), false, false, false, {}},
	};
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, entries);
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	DirectorySource<8> source(fat);
	SIM_EXPECT(source.Open("/") == ResultStatus::ok);
	std::vector<uint8> expected;
	AppendListingEntry(expected, static_cast<uint8>(ListingFlagTruncated | ListingFlagHasTime), 10, PackedTimeFatImage, "Reportin");
	SIM_EXPECT(source.Size() == static_cast<uint32>(expected.size()));
	CheckListingReads(source, expected);
}


// A path that names a file is notDirectory, and the source stays closed.
void TestFileIsNotADirectory() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, RootEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	DirectorySource<256> source(fat);
	SIM_EXPECT(source.Open("/ALPHA.BIN") == ResultStatus::notDirectory);
	std::vector<uint8> bytes(4);
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::notAvailable);
}


// The scripted listing covers the encoding: a size of 4 GiB or more is 0xFFFFFFFF with the flag of a time, a directory has the flag 1,
// a name with no time has no time flag, and "." and ".." are skipped.
void TestEncodingOfSizeTimeAndFlags() {
	ScriptedFileSystem scripted;
	DirectoryEntry dot;
	dot.isDirectory = true;
	scripted.listing.push_back(ScriptedEntry{".", dot});
	scripted.listing.push_back(ScriptedEntry{"..", dot});
	DirectoryEntry big;
	big.size = 0x100000000ull;
	big.hasModifiedTime = true;
	big.modified = FileTime{2026, 12, 9, 13, 45, 30};
	scripted.listing.push_back(ScriptedEntry{"BIG.DAT", big});
	DirectoryEntry small;
	small.size = 7;
	scripted.listing.push_back(ScriptedEntry{"SMALL", small});
	DirectoryEntry folder;
	folder.isDirectory = true;
	scripted.listing.push_back(ScriptedEntry{"FOLDER", folder});

	DirectorySource<256> source(scripted);
	SIM_EXPECT(source.Open("/") == ResultStatus::ok);
	std::vector<uint8> expected;
	AppendListingEntry(expected, ListingFlagHasTime, 0xFFFFFFFFu, PackedTime20261209, "BIG.DAT");
	AppendListingEntry(expected, 0, 7, 0, "SMALL");
	AppendListingEntry(expected, ListingFlagDirectory, 0, 0, "FOLDER");
	SIM_EXPECT(source.Size() == static_cast<uint32>(expected.size()));
	CheckListingReads(source, expected);
}


// The source keeps one directory handle at a time, closes it in Close, and reopens the directory for a backward read.
void TestOneDirectoryHandleAtATime() {
	ScriptedFileSystem scripted;
	DirectoryEntry small;
	small.size = 7;
	scripted.listing.push_back(ScriptedEntry{"SMALL", small});
	scripted.listing.push_back(ScriptedEntry{"OTHER", small});

	DirectorySource<256> source(scripted);
	SIM_EXPECT(source.Open("/") == ResultStatus::ok);
	SIM_EXPECT(scripted.openDirectories == 1u);
	std::vector<uint8> whole(source.Size());
	SIM_EXPECT(source.Read(0, std::span<uint8>(whole)) == ResultStatus::ok);
	const uint32 opensBefore = scripted.directoryOpens;
	std::vector<uint8> early(4);
	SIM_EXPECT(source.Read(0, std::span<uint8>(early)) == ResultStatus::ok);
	SIM_EXPECT(scripted.directoryOpens == opensBefore + 1u);
	SIM_EXPECT(scripted.peakOpenDirectories == 1u);
	source.Close();
	SIM_EXPECT(scripted.openDirectories == 0u);
	SIM_EXPECT(source.Read(0, std::span<uint8>(early)) == ResultStatus::notAvailable);
}


int main() {
	TestRootListingHasTheExactBytes();
	TestSubdirectoryListingSkipsDots();
	TestLongNameIsCutAndFlagged();
	TestFileIsNotADirectory();
	TestEncodingOfSizeTimeAndFlags();
	TestOneDirectoryHandleAtATime();
	return SimFinish("TestVubDirectorySource");
}
