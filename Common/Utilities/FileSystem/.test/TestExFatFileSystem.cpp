#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include "ExFatImage.h"
#include "FatTestDisk.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


// Host tests of the read-only exFAT module on volumes built by ExFatImage.h: the mount, the listing, the placement of a file through
// the FAT and contiguously, the valid length of a file, an empty file, a nested directory, the up-case match of a long name with
// non-ASCII letters, the timestamp, the seek and the chunked reads, and the write calls, which are readOnly.


namespace {


using Module = ExFatFileSystem<512, 4, 2, 128, 256>;


int failureCount = 0;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatFileSystem.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatFileSystem.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestExFatFileSystem.cpp:%d: %s is false\n", line, expression);
	}
}


void ExpectBytes(const std::vector<uint8>& actual, const std::vector<uint8>& expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatFileSystem.cpp:%d: %s holds %zu bytes that differ from the %zu expected\n", line, expression, actual.size(), expected.size());
	}
}


#define EX_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define EX_EQUAL(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define EX_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)
#define EX_BYTES(actual, expected) ExpectBytes(actual, expected, #actual, __LINE__)


std::vector<uint8> Text(std::string_view text) {
	return std::vector<uint8>(text.begin(), text.end());
}


std::vector<uint8> Pattern(std::size_t size, uint8 seed) {
	std::vector<uint8> data(size);
	for (std::size_t index = 0; index < size; index++) {
		data[index] = static_cast<uint8>(seed + index * 31);
	}

	return data;
}


ExFatTest::EntrySpec FileSpec(std::string name, std::vector<uint8> data) {
	ExFatTest::EntrySpec spec;
	spec.name = std::move(name);
	spec.data = std::move(data);
	return spec;
}


// The standard volume: 512-byte sectors and clusters, a fragmented file, a contiguous file, an empty file, a file whose valid length
// is shorter than its data length (through the FAT and contiguously), a long name with non-ASCII letters, and a nested directory.
std::vector<ExFatTest::EntrySpec> StandardEntries() {
	std::vector<ExFatTest::EntrySpec> entries;
	entries.push_back(FileSpec("README.TXT", Text("Hello from exFAT.\r\n")));

	ExFatTest::EntrySpec fragmented = FileSpec("FRAG.BIN", Pattern(3000, 7));
	fragmented.scattered = true;
	entries.push_back(fragmented);

	ExFatTest::EntrySpec contiguous = FileSpec("CONT.BIN", Pattern(2600, 9));
	contiguous.contiguous = true;
	entries.push_back(contiguous);

	entries.push_back(FileSpec("EMPTY.TXT", std::vector<uint8>()));

	std::vector<uint8> stored = Pattern(700, 3);
	stored.resize(1500, 0xEE);
	ExFatTest::EntrySpec partial = FileSpec("VDL.BIN", stored);
	partial.validLength = 700;
	entries.push_back(partial);

	ExFatTest::EntrySpec partialContiguous = FileSpec("VDLC.BIN", stored);
	partialContiguous.validLength = 700;
	partialContiguous.contiguous = true;
	entries.push_back(partialContiguous);

	entries.push_back(FileSpec("Ünïcödé-Ångström-Длинное-имя-😀.txt", Text("long name")));

	ExFatTest::EntrySpec directory;
	directory.name = "SUB";
	directory.directory = true;
	ExFatTest::EntrySpec nested;
	nested.name = "DEEP";
	nested.directory = true;
	nested.children.push_back(FileSpec("INNER.TXT", Text("inside the nested directory")));
	directory.children.push_back(nested);
	entries.push_back(directory);
	return entries;
}


ExFatTest::Image StandardImage() {
	ExFatTest::Image image(9, 0, 600);
	image.Build(StandardEntries());
	return image;
}


// Reads a whole file through the module, in chunks of chunkSize bytes, and returns the status of the last call.
template <typename FileSystem>
ResultStatus ReadWhole(FileSystem& fileSystem, std::string_view path, std::size_t chunkSize, std::vector<uint8>& out) {
	out.clear();
	FileHandle handle;
	ResultStatus status = fileSystem.Open(path, OpenMode::read, handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::vector<uint8> chunk(chunkSize);
	while (true) {
		std::size_t count = 0;
		status = fileSystem.Read(handle, chunk, count);
		if (status != ResultStatus::ok) {
			break;
		}

		if (count == 0) {
			break;
		}

		out.insert(out.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(count));
	}

	fileSystem.Close(handle);
	return status;
}


// The names of a directory's listing, in order.
std::vector<std::string> ListNames(Module& fileSystem, std::string_view path) {
	std::vector<std::string> names;
	DirectoryHandle handle;
	if (fileSystem.OpenDirectory(path, handle) != ResultStatus::ok) {
		return names;
	}

	while (true) {
		DirectoryEntry entry;
		std::array<char, 256> name{};
		ResultStatus status = fileSystem.ReadDirectory(handle, entry, name);
		if (status != ResultStatus::ok) {
			break;
		}

		names.push_back(std::string(name.data()));
	}

	fileSystem.CloseDirectory(handle);
	return names;
}


void TestMountAndListing() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	EX_TRUE(fileSystem.Type() == FileSystemType::exFat);

	std::vector<std::string> names = ListNames(fileSystem, "/");
	std::vector<std::string> expected = {"README.TXT", "FRAG.BIN", "CONT.BIN", "EMPTY.TXT", "VDL.BIN", "VDLC.BIN", "Ünïcödé-Ångström-Длинное-имя-😀.txt", "SUB"};
	EX_TRUE(names == expected);

	EX_STATUS(fileSystem.Unmount(), ResultStatus::ok);
	EX_STATUS(fileSystem.Unmount(), ResultStatus::noInit);
}


void TestFragmentedFile() {
	ExFatTest::Image image = StandardImage();
	const std::vector<uint32> chain = image.ChainOf(image.Placements()[1].firstCluster);
	EX_TRUE(chain.size() == 6);
	EX_TRUE(chain.size() >= 2 && chain[1] != chain[0] + 1);

	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	std::vector<uint8> data;
	EX_STATUS(ReadWhole(fileSystem, "/FRAG.BIN", 512, data), ResultStatus::ok);
	EX_BYTES(data, Pattern(3000, 7));

	FileStat stat;
	EX_STATUS(fileSystem.Stat("/FRAG.BIN", stat), ResultStatus::ok);
	EX_EQUAL(stat.size, 3000);
	EX_TRUE(!stat.isDirectory);
}


void TestContiguousFile() {
	ExFatTest::Image image = StandardImage();
	const ExFatTest::Placed placed = image.Placements()[2];
	EX_TRUE(placed.noFatChain);
	EX_TRUE(image.Bytes()[image.GetLayout().fatOffsetBytes + placed.firstCluster * 4] == 0);

	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	std::vector<uint8> data;
	EX_STATUS(ReadWhole(fileSystem, "/CONT.BIN", 300, data), ResultStatus::ok);
	EX_BYTES(data, Pattern(2600, 9));
}


void TestLongNameWithNonAsciiLetters() {
	Module fileSystem;
	ExFatTest::Image image = StandardImage();
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	std::vector<uint8> data;
	EX_STATUS(ReadWhole(fileSystem, "/Ünïcödé-Ångström-Длинное-имя-😀.txt", 64, data), ResultStatus::ok);
	EX_BYTES(data, Text("long name"));

	// The same name in upper case: the up-case table maps the letters, so the lookup matches.
	EX_STATUS(ReadWhole(fileSystem, "/ÜNÏCÖDÉ-ÅNGSTRÖM-ДЛИННОЕ-ИМЯ-😀.TXT", 64, data), ResultStatus::ok);
	EX_BYTES(data, Text("long name"));

	// A different letter does not match.
	EX_STATUS(ReadWhole(fileSystem, "/ÜNÏCÖDÉ-ÅNGSTRÖM-ДЛИННОЕ-ИМЯ-😁.TXT", 64, data), ResultStatus::noSuchFileOrDirectory);

	// The listing returns the name in UTF-8 as it is on the medium, whole.
	DirectoryHandle handle;
	EX_STATUS(fileSystem.OpenDirectory("/", handle), ResultStatus::ok);
	std::array<char, 256> name{};
	bool found = false;
	for (uint32 count = 0; count < 16 && !found; count++) {
		DirectoryEntry entry;
		if (fileSystem.ReadDirectory(handle, entry, name) != ResultStatus::ok) {
			break;
		}

		if (std::string_view(name.data()) == "Ünïcödé-Ångström-Длинное-имя-😀.txt") {
			found = true;
			EX_TRUE(!entry.nameTruncated);
			EX_EQUAL(entry.nameLength, std::string_view(name.data()).size());
		}
	}

	EX_TRUE(found);
	fileSystem.CloseDirectory(handle);
}


void TestValidLengthBelowDataLength() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	std::vector<uint8> expected = Pattern(700, 3);
	expected.resize(1500, 0);

	std::vector<uint8> data;
	EX_STATUS(ReadWhole(fileSystem, "/VDL.BIN", 512, data), ResultStatus::ok);
	EX_BYTES(data, expected);

	EX_STATUS(ReadWhole(fileSystem, "/VDLC.BIN", 1024, data), ResultStatus::ok);
	EX_BYTES(data, expected);

	FileStat stat;
	EX_STATUS(fileSystem.Stat("/VDL.BIN", stat), ResultStatus::ok);
	EX_EQUAL(stat.size, 1500);
}


void TestEmptyFile() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileStat stat;
	EX_STATUS(fileSystem.Stat("/EMPTY.TXT", stat), ResultStatus::ok);
	EX_EQUAL(stat.size, 0);

	FileHandle handle;
	EX_STATUS(fileSystem.Open("/EMPTY.TXT", OpenMode::read, handle), ResultStatus::ok);
	std::array<uint8, 8> buffer{};
	std::size_t count = 99;
	EX_STATUS(fileSystem.Read(handle, buffer, count), ResultStatus::ok);
	EX_EQUAL(count, 0);
	uint64 position = 99;
	EX_STATUS(fileSystem.Seek(handle, 0, SeekOrigin::end, position), ResultStatus::ok);
	EX_EQUAL(position, 0);
	EX_STATUS(fileSystem.Close(handle), ResultStatus::ok);
}


void TestNestedDirectory() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	std::vector<uint8> data;
	EX_STATUS(ReadWhole(fileSystem, "/SUB/DEEP/INNER.TXT", 8, data), ResultStatus::ok);
	EX_BYTES(data, Text("inside the nested directory"));

	std::vector<std::string> names = ListNames(fileSystem, "/SUB/DEEP");
	EX_TRUE(names.size() == 1 && names[0] == "INNER.TXT");

	FileStat stat;
	EX_STATUS(fileSystem.Stat("/SUB", stat), ResultStatus::ok);
	EX_TRUE(stat.isDirectory);

	FileHandle handle;
	EX_STATUS(fileSystem.Open("/SUB", OpenMode::read, handle), ResultStatus::isDirectory);
	DirectoryHandle directory;
	EX_STATUS(fileSystem.OpenDirectory("/README.TXT", directory), ResultStatus::notDirectory);
	EX_STATUS(fileSystem.Open("/SUB/NOPE.TXT", OpenMode::read, handle), ResultStatus::noSuchFileOrDirectory);
	EX_STATUS(fileSystem.Stat("/SUB/./DEEP", stat), ResultStatus::invalidParameter);
}


void TestSeekAndChunks() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	EX_STATUS(fileSystem.Open("/FRAG.BIN", OpenMode::read, handle), ResultStatus::ok);
	uint64 position = 0;
	EX_STATUS(fileSystem.Seek(handle, 1000, SeekOrigin::begin, position), ResultStatus::ok);
	EX_EQUAL(position, 1000);

	std::vector<uint8> expected = Pattern(3000, 7);
	std::array<uint8, 37> buffer{};
	std::size_t count = 0;
	EX_STATUS(fileSystem.Read(handle, buffer, count), ResultStatus::ok);
	EX_EQUAL(count, 37);
	EX_TRUE(std::equal(buffer.begin(), buffer.end(), expected.begin() + 1000));

	EX_STATUS(fileSystem.Seek(handle, -100, SeekOrigin::end, position), ResultStatus::ok);
	EX_EQUAL(position, 2900);
	std::vector<uint8> tail(200);
	EX_STATUS(fileSystem.Read(handle, tail, count), ResultStatus::ok);
	EX_EQUAL(count, 100);

	EX_STATUS(fileSystem.Seek(handle, -1, SeekOrigin::begin, position), ResultStatus::outOfRange);
	EX_STATUS(fileSystem.Close(handle), ResultStatus::ok);
	EX_STATUS(fileSystem.Read(handle, buffer, count), ResultStatus::badFileNumber);
}


void TestTimestampAndNameTruncation() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileStat stat;
	EX_STATUS(fileSystem.Stat("/README.TXT", stat), ResultStatus::ok);
	EX_TRUE(stat.hasModifiedTime);
	EX_EQUAL(stat.modified.year, 2020);
	EX_EQUAL(stat.modified.month, 6);
	EX_EQUAL(stat.modified.day, 10);
	EX_EQUAL(stat.modified.hour, 12);
	EX_EQUAL(stat.modified.second, 30);

	DirectoryHandle handle;
	EX_STATUS(fileSystem.OpenDirectory("/", handle), ResultStatus::ok);
	std::array<char, 6> small{};
	DirectoryEntry entry;
	EX_STATUS(fileSystem.ReadDirectory(handle, entry, small), ResultStatus::ok);
	EX_TRUE(std::string_view(small.data()) == "READM");
	EX_TRUE(entry.nameTruncated);
	fileSystem.CloseDirectory(handle);
}


void TestWriteCallsAreReadOnly() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	EX_STATUS(fileSystem.Open("/NEW.TXT", OpenMode::write | OpenMode::create, handle), ResultStatus::readOnly);
	EX_STATUS(fileSystem.Open("/README.TXT", OpenMode::read | OpenMode::write, handle), ResultStatus::readOnly);
	EX_STATUS(fileSystem.Open("/README.TXT", OpenMode::read | OpenMode::truncate | OpenMode::write, handle), ResultStatus::readOnly);
	std::array<uint8, 4> data{};
	std::size_t written = 9;
	EX_STATUS(fileSystem.Write(handle, data, written), ResultStatus::readOnly);
	EX_EQUAL(written, 0);
	EX_STATUS(fileSystem.Rename("/README.TXT", "/OTHER.TXT"), ResultStatus::readOnly);
	EX_STATUS(fileSystem.Remove("/README.TXT"), ResultStatus::readOnly);
	EX_STATUS(fileSystem.MakeDirectory("/NEWDIR"), ResultStatus::readOnly);
	EX_STATUS(fileSystem.RemoveDirectory("/SUB"), ResultStatus::readOnly);
	EX_STATUS(fileSystem.Open("/README.TXT", static_cast<OpenMode>(0), handle), ResultStatus::invalidParameter);
}


// Names that are not well-formed UTF-8 (RFC 3629, section 3): an overlong slash, an overlong U+0000, an encoded surrogate, a code
// point above U+10FFFF, and a sequence cut at the end. The module is read-only, so a name can only be refused on lookup: each is
// invalidParameter for Open and Stat, and the listing of the root is unchanged.
void TestInvalidUtf8NamesAreRefused() {
	const std::array<std::string_view, 5> names = {
		"/a\xC0\xAF.txt",
		"/a\xE0\x80\x80.txt",
		"/a\xED\xA0\x80.txt",
		"/a\xF4\x90\x80\x80.txt",
		"/ab\xE2\x82",
	};

	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	const std::vector<std::string> before = ListNames(fileSystem, "/");

	for (std::string_view name : names) {
		FileHandle handle;
		FileStat stat;
		EX_STATUS(fileSystem.Open(name, OpenMode::read, handle), ResultStatus::invalidParameter);
		EX_STATUS(fileSystem.Stat(name, stat), ResultStatus::invalidParameter);
	}

	EX_TRUE(ListNames(fileSystem, "/") == before);
}


// Valid 2-, 3- and 4-byte names are found, read and listed with the same UTF-8 text.
void TestValidUtf8NamesOpenAndList() {
	const std::array<std::string_view, 3> names = {
		"/caf\xC3\xA9.txt",
		"/\xE2\x82\xAC.txt",
		"/\xF0\x9F\x98\x80.txt",
	};

	std::vector<ExFatTest::EntrySpec> entries;
	for (std::string_view name : names) {
		entries.push_back(FileSpec(std::string(name.substr(1)), Text("valid")));
	}

	ExFatTest::Image image(9, 0, 600);
	image.Build(entries);
	Module fileSystem;
	FatTest::Disk disk(512, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	for (std::string_view name : names) {
		std::vector<uint8> data;
		EX_STATUS(ReadWhole(fileSystem, name, 64, data), ResultStatus::ok);
		EX_BYTES(data, Text("valid"));
	}

	const std::vector<std::string> listed = ListNames(fileSystem, "/");
	EX_EQUAL(listed.size(), names.size());
	for (std::string_view name : names) {
		EX_TRUE(std::find(listed.begin(), listed.end(), std::string(name.substr(1))) != listed.end());
	}
}


// A volume with 4096-byte sectors and clusters. The module reads it through a 4096-byte device, and through a 512-byte device,
// whose blocks are smaller than a sector.
void TestSectorBytes4096() {
	ExFatTest::Image image(12, 0, 200);
	image.Build(StandardEntries());

	ExFatFileSystem<4096, 2, 1, 128, 256> wide;
	FatTest::Disk wideDisk(4096, image.Bytes());
	EX_STATUS(wide.Mount(wideDisk), ResultStatus::ok);
	std::vector<uint8> data;
	EX_STATUS(ReadWhole(wide, "/FRAG.BIN", 1000, data), ResultStatus::ok);
	EX_BYTES(data, Pattern(3000, 7));
	EX_STATUS(wide.Unmount(), ResultStatus::ok);

	ExFatFileSystem<4096, 2, 1, 128, 256> narrow;
	FatTest::Disk narrowDisk(512, image.Bytes());
	EX_STATUS(narrow.Mount(narrowDisk), ResultStatus::ok);
	EX_STATUS(ReadWhole(narrow, "/VDL.BIN", 512, data), ResultStatus::ok);
	EX_EQUAL(data.size(), 1500);
}


// A device block larger than the module's sector is refused: the sector cannot be read whole.
void TestDeviceBlockLargerThanSector() {
	ExFatTest::Image image = StandardImage();
	Module fileSystem;
	FatTest::Disk disk(4096, image.Bytes());
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::notSupported);
}


void TestUnmountedCalls() {
	Module fileSystem;
	FileHandle handle;
	EX_STATUS(fileSystem.Open("/README.TXT", OpenMode::read, handle), ResultStatus::noInit);
	FileStat stat;
	EX_STATUS(fileSystem.Stat("/", stat), ResultStatus::noInit);
}
}


int main() {
	TestMountAndListing();
	TestFragmentedFile();
	TestContiguousFile();
	TestLongNameWithNonAsciiLetters();
	TestValidLengthBelowDataLength();
	TestEmptyFile();
	TestNestedDirectory();
	TestSeekAndChunks();
	TestTimestampAndNameTruncation();
	TestWriteCallsAreReadOnly();
	TestInvalidUtf8NamesAreRefused();
	TestValidUtf8NamesOpenAndList();
	TestSectorBytes4096();
	TestDeviceBlockLargerThanSector();
	TestUnmountedCalls();

	if (failureCount != 0) {
		std::printf("exFAT file system tests failed: %d\n", failureCount);
		return 1;
	}

	std::printf("exFAT file system tests passed\n");
	return 0;
}
