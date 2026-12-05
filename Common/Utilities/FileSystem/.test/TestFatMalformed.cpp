#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include "FatFixture.h"
#include "FatImage.h"
#include "FatTestDisk.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


// Host tests of a malformed FAT volume. Every case mounts a deliberately damaged image or drives a damaged chain and
// requires a defined status: notRecognized at mount, or invalidData (or the documented status) at run time. No case may read
// or write outside the module's buffers, and no case may loop for ever.


namespace {


int failureCount = 0;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatMalformed.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatMalformed.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestFatMalformed.cpp:%d: %s is false\n", line, expression);
	}
}


#define FM_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define FM_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define FM_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)


using Fat = FatFileSystem<512, 4, 2, 128, 256, true>;


std::vector<uint8> Text(std::string_view text) {
	std::vector<uint8> data(text.size());
	std::copy(text.begin(), text.end(), data.begin());
	return data;
}


std::vector<uint8> Pattern(std::size_t size, uint8 seed) {
	std::vector<uint8> data(size);
	for (std::size_t index = 0; index < size; index++) {
		data[index] = static_cast<uint8>(seed + index * 31);
	}

	return data;
}


void Patch16(std::vector<uint8>& bytes, std::size_t offset, uint16 value) {
	bytes[offset] = static_cast<uint8>(value & 0xFF);
	bytes[offset + 1] = static_cast<uint8>(value >> 8);
}


void Patch32(std::vector<uint8>& bytes, std::size_t offset, uint32 value) {
	bytes[offset] = static_cast<uint8>(value & 0xFF);
	bytes[offset + 1] = static_cast<uint8>((value >> 8) & 0xFF);
	bytes[offset + 2] = static_cast<uint8>((value >> 16) & 0xFF);
	bytes[offset + 3] = static_cast<uint8>((value >> 24) & 0xFF);
}


void SetFat(std::vector<uint8>& bytes, const FatTest::Layout& layout, uint32 cluster, uint32 value) {
	for (uint32 copy = 0; copy < layout.fatCount; copy++) {
		std::size_t base = static_cast<std::size_t>(layout.FatOffset()) + static_cast<std::size_t>(copy) * layout.fatSectors * layout.bytesPerSector;
		if (layout.type == FileSystemType::fat12) {
			std::size_t offset = base + cluster + cluster / 2;
			uint16 pair = static_cast<uint16>(bytes[offset] | (static_cast<uint16>(bytes[offset + 1]) << 8));
			if ((cluster & 1) != 0) {
				pair = static_cast<uint16>((pair & 0x000F) | ((value & 0x0FFF) << 4));
			} else {
				pair = static_cast<uint16>((pair & 0xF000) | (value & 0x0FFF));
			}

			bytes[offset] = static_cast<uint8>(pair & 0xFF);
			bytes[offset + 1] = static_cast<uint8>(pair >> 8);
		} else if (layout.type == FileSystemType::fat16) {
			Patch16(bytes, base + static_cast<std::size_t>(cluster) * 2, static_cast<uint16>(value));
		} else {
			Patch32(bytes, base + static_cast<std::size_t>(cluster) * 4, value & 0x0FFFFFFF);
		}
	}
}


FatTest::Layout MakeImage(FileSystemType type, uint32 clusters, std::vector<FatTest::EntrySpec> entries, std::vector<uint8>& bytes) {
	FatTest::Image image(type, 512, 1, clusters);
	image.Build(std::move(entries));
	bytes = image.Bytes();
	return image.GetLayout();
}


ResultStatus MountBytes(std::vector<uint8> bytes) {
	FatTest::Disk disk(512, std::move(bytes));
	Fat fileSystem;
	return fileSystem.Mount(disk);
}


void TestBpbFields() {
	auto check = [](FileSystemType type, uint32 clusters, const std::function<void(std::vector<uint8>&, const FatTest::Layout&)>& patch, int line) {
		std::vector<uint8> bytes;
		FatTest::Layout layout = MakeImage(type, clusters, {}, bytes);
		patch(bytes, layout);
		ResultStatus status = MountBytes(std::move(bytes));
		if (status != ResultStatus::notRecognized) {
			failureCount++;
			std::fprintf(stderr, "TestFatMalformed.cpp:%d: the mount is %u, expected notRecognized\n", line, static_cast<unsigned>(status));
		}
	};

	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { Patch16(bytes, 11, 1000); }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { Patch16(bytes, 11, 256); }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { Patch16(bytes, 11, 8192); }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { bytes[13] = 0; }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { bytes[13] = 3; }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { Patch16(bytes, 22, 0); }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { Patch16(bytes, 14, 0); }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { bytes[16] = 3; }, __LINE__);
	check(FileSystemType::fat16, 5000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { Patch16(bytes, 17, 100); }, __LINE__);
	check(FileSystemType::fat32, 66000, [](std::vector<uint8>& bytes, const FatTest::Layout&) { Patch32(bytes, 44, 0x0FFFFFFF); }, __LINE__);

	// A total sector count beyond the device: the image loses its last sector.
	{
		std::vector<uint8> bytes;
		MakeImage(FileSystemType::fat16, 5000, {}, bytes);
		bytes.resize(bytes.size() - 512);
		FM_STATUS(MountBytes(std::move(bytes)), ResultStatus::notRecognized);
	}
}


ResultStatus OpenRead(Fat& fileSystem, std::string_view path, std::size_t bytes, std::size_t& read) {
	FileHandle handle;
	ResultStatus status = fileSystem.Open(path, OpenMode::read, handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::vector<uint8> buffer(bytes);
	status = fileSystem.Read(handle, buffer, read);
	fileSystem.Close(handle);
	return status;
}


void TestClusterChains() {
	// A good three-cluster file: clusters 2, 3, 4. The root entry is at slot 0.
	std::vector<uint8> bytes;
	FatTest::Layout layout = MakeImage(FileSystemType::fat12, 600, {{"BAD.TXT", "", Pattern(3 * 512, 1), false, false, false, {}}}, bytes);
	std::size_t entry = static_cast<std::size_t>(layout.RootSector()) * layout.bytesPerSector;

	// The first cluster below 2 is invalidData when read.
	{
		std::vector<uint8> damaged = bytes;
		Patch16(damaged, entry + 20, 0);
		Patch16(damaged, entry + 26, 1);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		std::size_t read = 0;
		FM_STATUS(OpenRead(fileSystem, "/BAD.TXT", 16, read), ResultStatus::invalidData);
	}

	// A next cluster that is free is invalidData.
	{
		std::vector<uint8> damaged = bytes;
		SetFat(damaged, layout, 2, 0);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		std::size_t read = 0;
		FM_STATUS(OpenRead(fileSystem, "/BAD.TXT", 2 * 512, read), ResultStatus::invalidData);
		FM_EQ(read, 512);
	}

	// A next cluster beyond the count is invalidData.
	{
		std::vector<uint8> damaged = bytes;
		SetFat(damaged, layout, 2, 700);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		std::size_t read = 0;
		FM_STATUS(OpenRead(fileSystem, "/BAD.TXT", 2 * 512, read), ResultStatus::invalidData);
	}

	// A loop A to B to A is caught when a seek walks more than the cluster count of it.
	{
		std::vector<uint8> damaged = bytes;
		Patch32(damaged, entry + 28, 700 * 512);
		SetFat(damaged, layout, 2, 3);
		SetFat(damaged, layout, 3, 2);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FM_STATUS(fileSystem.Open("/BAD.TXT", OpenMode::read, handle), ResultStatus::ok);
		uint64 position = 0;
		FM_STATUS(fileSystem.Seek(handle, 640 * 512, SeekOrigin::begin, position), ResultStatus::ok);
		std::size_t read = 0;
		std::array<uint8, 512> buffer{};
		FM_STATUS(fileSystem.Read(handle, buffer, read), ResultStatus::invalidData);
		fileSystem.Close(handle);
	}

	// A chain longer than the file size is not walked: the file reads its size and stops.
	{
		std::vector<uint8> damaged = bytes;
		Patch32(damaged, entry + 28, 100);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		std::size_t read = 0;
		FM_STATUS(OpenRead(fileSystem, "/BAD.TXT", 512, read), ResultStatus::ok);
		FM_EQ(read, 100);
	}

	// A chain shorter than the file size is invalidData at the missing cluster.
	{
		std::vector<uint8> damaged = bytes;
		Patch32(damaged, entry + 28, 3 * 512);
		SetFat(damaged, layout, 2, 0x0FFF);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		std::size_t read = 0;
		FM_STATUS(OpenRead(fileSystem, "/BAD.TXT", 3 * 512, read), ResultStatus::invalidData);
		FM_EQ(read, 512);
	}
}


void TestDirectories() {
	FatTest::EntrySpec sub;
	sub.shortName = "SUB";
	sub.directory = true;
	sub.children.push_back({"B.TXT", "", Text("inside"), false, false, false, {}});
	FatTest::EntrySpec self;
	self.shortName = "SELF";
	self.directory = true;
	sub.children.push_back(self);

	std::vector<uint8> bytes;
	FatTest::Layout layout = MakeImage(FileSystemType::fat12, 600, {sub}, bytes);

	std::size_t subEntry = static_cast<std::size_t>(layout.RootSector()) * layout.bytesPerSector;
	uint32 subCluster = static_cast<uint32>(bytes[subEntry + 26] | (static_cast<uint16>(bytes[subEntry + 27]) << 8));
	std::size_t subDir = static_cast<std::size_t>(layout.DataSector(subCluster, 0)) * layout.bytesPerSector;

	// A child directory that points to its parent (a loop) still resolves and lists without recursion.
	{
		std::vector<uint8> damaged = bytes;
		Patch16(damaged, subDir + 3 * 32 + 20, static_cast<uint16>(subCluster >> 16));
		Patch16(damaged, subDir + 3 * 32 + 26, static_cast<uint16>(subCluster & 0xFFFF));
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

		DirectoryHandle handle;
		FM_STATUS(fileSystem.OpenDirectory("/SUB/SELF", handle), ResultStatus::ok);
		std::array<char, 32> name{};
		DirectoryEntry entry;
		FM_STATUS(fileSystem.ReadDirectory(handle, entry, name), ResultStatus::ok);
		FM_STATUS(fileSystem.CloseDirectory(handle), ResultStatus::ok);
	}

	// A dot-dot entry that points elsewhere is never used by a path, so listing and reading still work.
	{
		std::vector<uint8> damaged = bytes;
		Patch16(damaged, subDir + 1 * 32 + 20, 0);
		Patch16(damaged, subDir + 1 * 32 + 26, 999);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		std::size_t read = 0;
		FM_STATUS(OpenRead(fileSystem, "/SUB/B.TXT", 16, read), ResultStatus::ok);
		FM_EQ(read, 6);
	}

	// A directory chain that loops is stopped by the cluster count, with invalidData. The slots after the real entries are
	// marked deleted, so the end marker does not stop the listing before the chain end.
	{
		std::vector<uint8> damaged = bytes;
		for (std::size_t slot = 4; slot < 16; slot++) {
			damaged[subDir + slot * 32] = 0xE5;
		}

		SetFat(damaged, layout, subCluster, subCluster);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		DirectoryHandle handle;
		FM_STATUS(fileSystem.OpenDirectory("/SUB", handle), ResultStatus::ok);

		DirectoryEntry entry;
		std::array<char, 32> name{};
		ResultStatus status = ResultStatus::ok;
		for (uint32 count = 0; count < 10000 && status == ResultStatus::ok; count++) {
			status = fileSystem.ReadDirectory(handle, entry, name);
		}

		FM_STATUS(status, ResultStatus::invalidData);
		fileSystem.CloseDirectory(handle);
	}
}


void TestLongNames() {
	FatTest::EntrySpec file;
	file.shortName = "LONGFI~1.TXT";
	file.longName = "A long name.txt";
	file.data = Text("data");

	std::vector<uint8> bytes;
	FatTest::Layout layout = MakeImage(FileSystemType::fat16, 5000, {file}, bytes);
	std::size_t first = static_cast<std::size_t>(layout.RootSector()) * layout.bytesPerSector;

	// Each damaged long-name set falls back to the short name.
	auto checkFallback = [&](uint8 sequence0, bool lastEntry, uint8 sequence1, uint8 checksumXor, int line) {
		std::vector<uint8> damaged = bytes;
		damaged[first] = static_cast<uint8>(sequence0 | (lastEntry ? 0x40 : 0x00));
		damaged[first + 32] = sequence1;
		damaged[first + 13] = static_cast<uint8>(damaged[first + 13] ^ checksumXor);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		ResultStatus status = fileSystem.Mount(disk);
		if (status != ResultStatus::ok) {
			failureCount++;
			std::fprintf(stderr, "TestFatMalformed.cpp:%d: the mount is %u\n", line, static_cast<unsigned>(status));
			return;
		}

		FileHandle handle;
		status = fileSystem.Open("/A long name.txt", OpenMode::read, handle);
		if (status != ResultStatus::noSuchFileOrDirectory) {
			failureCount++;
			std::fprintf(stderr, "TestFatMalformed.cpp:%d: the long name open is %u, expected noSuchFileOrDirectory\n", line, static_cast<unsigned>(status));
		}

		status = fileSystem.Open("/LONGFI~1.TXT", OpenMode::read, handle);
		if (status != ResultStatus::ok) {
			failureCount++;
			std::fprintf(stderr, "TestFatMalformed.cpp:%d: the short name open is %u\n", line, static_cast<unsigned>(status));
		} else {
			fileSystem.Close(handle);
		}
	};

	checkFallback(1, true, 0x42, 0, __LINE__);      // out of order
	checkFallback(2, false, 1, 0, __LINE__);        // missing first entry: slot 0 loses its 0x40
	checkFallback(2, true, 1, 0x01, __LINE__);      // checksum mismatch
	checkFallback(21, true, 1, 0, __LINE__);        // ordinal past 20

	// A name longer than the caller's buffer is copied as a prefix and reported truncated.
	{
		FatTest::Disk disk(512, bytes);
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		DirectoryHandle handle;
		FM_STATUS(fileSystem.OpenDirectory("/", handle), ResultStatus::ok);
		DirectoryEntry entry;
		std::array<char, 4> name{};
		FM_STATUS(fileSystem.ReadDirectory(handle, entry, name), ResultStatus::ok);
		FM_TRUE(entry.nameTruncated);
		FM_EQ(entry.nameLength, std::string_view("A long name.txt").size());
		FM_TRUE(name[0] == 'A' && name[1] == ' ' && name[2] == 'l' && name[3] == 0);
		FM_STATUS(fileSystem.CloseDirectory(handle), ResultStatus::ok);
	}
}


void TestWritePath() {
	// Every data cluster is in use: allocation reports noSpaceLeftOnDevice.
	{
		std::vector<uint8> bytes;
		FatTest::Layout layout = MakeImage(FileSystemType::fat12, 20, {}, bytes);
		for (uint32 cluster = 2; cluster <= layout.MaxCluster(); cluster++) {
			SetFat(bytes, layout, cluster, layout.type == FileSystemType::fat12 ? 0x0FFF : 0xFFFF);
		}

		FatTest::Disk disk(512, std::move(bytes));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FM_STATUS(fileSystem.Open("/NEW.TXT", OpenMode::write | OpenMode::create, handle), ResultStatus::ok);
		std::array<uint8, 8> data = {'n', 'e', 'w', ' ', 'd', 'a', 't', 'a'};
		std::size_t written = 0;
		FM_STATUS(fileSystem.Write(handle, data, written), ResultStatus::noSpaceLeftOnDevice);
		fileSystem.Close(handle);
	}

	// A file whose size claims a cluster its chain does not own: a write there is invalidData, and nothing is written.
	{
		std::vector<uint8> bytes;
		FatTest::Layout layout = MakeImage(FileSystemType::fat12, 600, {{"BAD.TXT", "", Pattern(4 * 512, 2), false, false, false, {}}}, bytes);
		SetFat(bytes, layout, 3, 0x0FFF);

		FatTest::Disk disk(512, std::move(bytes));
		Fat fileSystem;
		FM_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FM_STATUS(fileSystem.Open("/BAD.TXT", OpenMode::write, handle), ResultStatus::ok);
		uint64 position = 0;
		FM_STATUS(fileSystem.Seek(handle, 3 * 512, SeekOrigin::begin, position), ResultStatus::ok);
		std::array<uint8, 512> data{};
		std::size_t written = 0;
		FM_STATUS(fileSystem.Write(handle, data, written), ResultStatus::invalidData);
		FM_EQ(written, 0);
		fileSystem.Close(handle);
	}
}
}


int main() {
	TestBpbFields();
	TestClusterChains();
	TestDirectories();
	TestLongNames();
	TestWritePath();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d malformed FAT test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("malformed FAT tests passed\n");
	return 0;
}
