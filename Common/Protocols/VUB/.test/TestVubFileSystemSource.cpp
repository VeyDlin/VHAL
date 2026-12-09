#include "FileSystemDoubles.h"
#include "SimCheck.h"
#include <Protocols/VUB/Files/FileSystemSource.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/.test/FatFixture.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

using namespace VUB;


// FileSystemSource over a FAT module: a file is read whole, in parts, at random offsets and backward; its size, tag and errors are checked.
// The image holds BIG.BIN (5000 bytes of FilePattern) and a directory SUB with INNER.TXT (10 bytes). A ForwardingFileSystem counts the seeks.


using Fat = FatFileSystem<512, 4, 2, 128, 256, true>;


std::vector<FatTest::EntrySpec> ImageEntries() {
	return {
		FatTest::EntrySpec{"BIG.BIN", "", FilePattern(5000), false, false, false, {}},
		FatTest::EntrySpec{"SUB", "", {}, true, false, false, {FatTest::EntrySpec{"INNER.TXT", "", FilePattern(10), false, false, false, {}}}},
	};
}


// The whole file, from offset 0 to its size.
void TestWholeFileReadsItsBytes() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	SIM_EXPECT(source.Size() == 5000u);
	std::vector<uint8> whole(5000);
	SIM_EXPECT(source.Read(0, std::span<uint8>(whole)) == ResultStatus::ok);
	SIM_EXPECT(whole == FilePattern(5000));
}


// Parts read in order, and none of them seeks: the file's position moves with the reads.
void TestPartsInOrderNeverSeek() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	ForwardingFileSystem forwarding(fat);
	FileSystemSource source(forwarding);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	std::vector<uint8> parts(5000);
	for (uint32 offset = 0; offset < 5000; offset += 700) {
		const uint32 length = std::min<uint32>(700, 5000 - offset);
		SIM_EXPECT(source.Read(offset, std::span<uint8>(parts.data() + offset, length)) == ResultStatus::ok);
	}

	SIM_EXPECT(parts == FilePattern(5000));
	SIM_EXPECT(forwarding.seekCount == 0u);
}


// Random reads at random offsets and lengths, each compared with the pattern at the same offsets.
void TestRandomOffsetsReadTheSameBytes() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	const std::vector<uint8> expected = FilePattern(5000);
	uint32 state = 12345u;
	for (uint32 round = 0; round < 300; round++) {
		const uint32 offset = NextRandom(state) % 5000u;
		uint32 length = 1u + NextRandom(state) % 400u;
		if (offset + length > 5000u) {
			length = 5000u - offset;
		}

		std::vector<uint8> got(length);
		SIM_EXPECT(source.Read(offset, std::span<uint8>(got)) == ResultStatus::ok);
		SIM_EXPECT(std::equal(got.begin(), got.end(), expected.begin() + static_cast<std::ptrdiff_t>(offset)));
	}
}


// A read before the position seeks once, and the bytes are the bytes at that offset.
void TestBackwardReadSeeksAndReadsTheBytes() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	ForwardingFileSystem forwarding(fat);
	FileSystemSource source(forwarding);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	std::vector<uint8> late(100);
	SIM_EXPECT(source.Read(4000, std::span<uint8>(late)) == ResultStatus::ok);
	const uint32 seeksBefore = forwarding.seekCount;
	std::vector<uint8> early(100);
	SIM_EXPECT(source.Read(10, std::span<uint8>(early)) == ResultStatus::ok);
	SIM_EXPECT(forwarding.seekCount == seeksBefore + 1u);
	const std::vector<uint8> expected = FilePattern(5000);
	SIM_EXPECT(early == std::vector<uint8>(expected.begin() + 10, expected.begin() + 110));
	SIM_EXPECT(late == std::vector<uint8>(expected.begin() + 4000, expected.begin() + 4100));
}


// The size is the file's size. The FAT image gives the file its date, so the tag folds that time in; a file with no modified time has the
// tag of its size alone.
void TestSizeAndTagWithFatTime() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	SIM_EXPECT(source.Size() == 5000u);
	SIM_EXPECT(source.Tag() == (5000u ^ PackedTimeFatImage));
}


// A file with no modified time has the tag of its size.
void TestTagIsTheSizeWithoutModifiedTime() {
	ScriptedFileSystem scripted;
	scripted.stat.size = 5000;
	scripted.stat.hasModifiedTime = false;
	FileSystemSource source(scripted);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	SIM_EXPECT(source.Tag() == 5000u);
}


// A short read, one past the size or a range that leaves the file, is outOfRange, as MemorySource answers.
void TestShortReadIsOutOfRange() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	std::vector<uint8> tail(20);
	SIM_EXPECT(source.Read(4990, std::span<uint8>(tail)) == ResultStatus::outOfRange);
	SIM_EXPECT(source.Read(5001, std::span<uint8>(tail.data(), 0)) == ResultStatus::outOfRange);
	SIM_EXPECT(source.Read(5000, std::span<uint8>(tail.data(), 0)) == ResultStatus::ok);
}


// A missing file is the module's error from Stat, and the source stays closed.
void TestMissingFileIsPassedOn() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/NONE.BIN") == ResultStatus::noSuchFileOrDirectory);
	std::vector<uint8> bytes(4);
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::notAvailable);
}


// A directory path is isDirectory.
void TestDirectoryPathIsRefused() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/SUB") == ResultStatus::isDirectory);
}


// A file of 4 GiB or more is refused with outOfRange, and Open does not open it.
void TestFourGibibyteFileIsRefused() {
	ScriptedFileSystem scripted;
	scripted.stat.size = 0x100000000ull;
	FileSystemSource source(scripted);
	SIM_EXPECT(source.Open("/HUGE.BIN") == ResultStatus::outOfRange);
	SIM_EXPECT(scripted.fileOpens == 0u);
}


// The tag folds the packed modified time into the size: the size XOR PackedTime20261209.
void TestTagFoldsTheModifiedTime() {
	ScriptedFileSystem scripted;
	scripted.stat.size = 300;
	scripted.stat.hasModifiedTime = true;
	scripted.stat.modified = FileTime{2026, 12, 9, 13, 45, 30};
	FileSystemSource source(scripted);
	SIM_EXPECT(source.Open("/FILE.BIN") == ResultStatus::ok);
	SIM_EXPECT(source.Tag() == (300u ^ PackedTime20261209));
}


// A module's error on a read is passed on, and a busy one is not: the transfer would ask for the same part again.
void TestFileSystemErrorIsPassedOn() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	ForwardingFileSystem forwarding(fat);
	FileSystemSource source(forwarding);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	std::vector<uint8> bytes(16);
	forwarding.readStatus = ResultStatus::ioError;
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::ioError);
	forwarding.readStatus = ResultStatus::busy;
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::deviceOrResourceBusy);
	forwarding.readStatus = ResultStatus::ok;
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::ok);
	SIM_EXPECT(std::equal(bytes.begin(), bytes.end(), FilePattern(16).begin()));
}


// Opening a file closes the one it had open: ten opens in a row work, where the module holds four open files.
void TestOpenClosesThePreviousFile() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	for (uint32 round = 0; round < 10; round++) {
		SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
		SIM_EXPECT(source.Size() == 5000u);
	}
}


// The destructor closes the file: ten sources, each opened and left to its destructor, work where the module holds four open files.
void TestDestructorClosesTheFile() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	for (uint32 round = 0; round < 10; round++) {
		FileSystemSource source(fat);
		SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	}
}


// After Close, a read is notAvailable, and the source's CRC is the default: it is not supported.
void TestCloseThenReadIsNotAvailable() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, ImageEntries());
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	source.Close();
	std::vector<uint8> bytes(4);
	SIM_EXPECT(source.Read(0, std::span<uint8>(bytes)) == ResultStatus::notAvailable);
	SIM_EXPECT(source.Crc32().IsErr());
}


int main() {
	TestWholeFileReadsItsBytes();
	TestPartsInOrderNeverSeek();
	TestRandomOffsetsReadTheSameBytes();
	TestBackwardReadSeeksAndReadsTheBytes();
	TestSizeAndTagWithFatTime();
	TestTagIsTheSizeWithoutModifiedTime();
	TestShortReadIsOutOfRange();
	TestMissingFileIsPassedOn();
	TestDirectoryPathIsRefused();
	TestFourGibibyteFileIsRefused();
	TestTagFoldsTheModifiedTime();
	TestFileSystemErrorIsPassedOn();
	TestOpenClosesThePreviousFile();
	TestDestructorClosesTheFile();
	TestCloseThenReadIsNotAvailable();
	return SimFinish("TestVubFileSystemSource");
}
