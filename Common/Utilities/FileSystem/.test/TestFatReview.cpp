#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include "FatImage.h"
#include "FatFixture.h"
#include "FatTestDisk.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


// The tests of the security review findings: an unchecked first cluster from a directory entry, a namespace or truncate
// operation on an open file, and an incomplete long-name set on delete or restart. Each was red before its fix.


namespace {


int failureCount = 0;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatReview.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatReview.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define FR_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define FR_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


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


FatTest::Layout MakeImage(FileSystemType type, uint32 clusters, std::vector<FatTest::EntrySpec> entries, std::vector<uint8>& bytes) {
	FatTest::Image image(type, 512, 1, clusters);
	image.Build(std::move(entries));
	bytes = image.Bytes();
	return image.GetLayout();
}


void PatchCluster(std::vector<uint8>& bytes, std::size_t entry, uint32 cluster) {
	Patch16(bytes, entry + 20, static_cast<uint16>(cluster >> 16));
	Patch16(bytes, entry + 26, static_cast<uint16>(cluster & 0xFFFF));
}


void TestFirstClusterBounds() {
	// A one-cluster file with 100 bytes of data.
	std::vector<uint8> bytes;
	FatTest::Layout layout = MakeImage(FileSystemType::fat16, 5000, {{"BAD.TXT", "", Pattern(100, 1), false, false, false, {}}}, bytes);
	std::size_t entry = static_cast<std::size_t>(layout.RootSector()) * layout.bytesPerSector;
	uint32 firstData = layout.firstDataSector;

	// A non-empty file whose first cluster is past the cluster count is corruption.
	{
		std::vector<uint8> damaged = bytes;
		PatchCluster(damaged, entry, layout.MaxCluster() + 1);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FR_STATUS(fileSystem.Open("/BAD.TXT", OpenMode::write, handle), ResultStatus::invalidData);
	}

	// A non-empty file whose first cluster is 0 is corruption.
	{
		std::vector<uint8> damaged = bytes;
		PatchCluster(damaged, entry, 0);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FR_STATUS(fileSystem.Open("/BAD.TXT", OpenMode::write, handle), ResultStatus::invalidData);
	}

	// A cluster that wraps the 32-bit data-sector sum must not reach a write: the open refuses it.
	{
		std::vector<uint8> damaged = bytes;
		uint32 wrapped = static_cast<uint32>(5u - firstData) + 2u;
		PatchCluster(damaged, entry, wrapped);
		FatTest::Disk disk(512, std::move(damaged));
		Fat fileSystem;
		FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FR_STATUS(fileSystem.Open("/BAD.TXT", OpenMode::write, handle), ResultStatus::invalidData);
	}

	// The high word of a FAT12 or FAT16 entry is not a cluster: the low word is used.
	{
		std::vector<uint8> fat12;
		FatTest::Layout fat12Layout = MakeImage(FileSystemType::fat12, 300, {{"HIGH.TXT", "", Pattern(100, 2), false, false, false, {}}}, fat12);
		std::size_t fat12Entry = static_cast<std::size_t>(fat12Layout.RootSector()) * fat12Layout.bytesPerSector;
		Patch16(fat12, fat12Entry + 20, 0xABCD);
		FatTest::Disk disk(512, std::move(fat12));
		Fat fileSystem;
		FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FR_STATUS(fileSystem.Open("/HIGH.TXT", OpenMode::read, handle), ResultStatus::ok);
		std::array<uint8, 100> data{};
		std::size_t read = 0;
		FR_STATUS(fileSystem.Read(handle, data, read), ResultStatus::ok);
		FR_EQ(read, 100);
		fileSystem.Close(handle);
	}

	// A size of zero with a first cluster of zero is a valid empty file.
	{
		std::vector<uint8> empty;
		MakeImage(FileSystemType::fat16, 5000, {{"EMPTY.TXT", "", std::vector<uint8>(), false, false, false, {}}}, empty);
		FatTest::Disk disk(512, std::move(empty));
		Fat fileSystem;
		FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FR_STATUS(fileSystem.Open("/EMPTY.TXT", OpenMode::read, handle), ResultStatus::ok);
		fileSystem.Close(handle);
	}
}


void TestBusyWhileOpen() {
	FatTest::EntrySpec directory;
	directory.shortName = "DIR";
	directory.directory = true;
	directory.children.push_back({"A.TXT", "", Text("data"), false, false, false, {}});

	std::vector<uint8> bytes;
	MakeImage(FileSystemType::fat16, 5000, {{"ROOT.TXT", "", Text("root"), false, false, false, {}}, directory}, bytes);
	FatTest::Disk disk(512, std::move(bytes));
	Fat fileSystem;
	FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	FR_STATUS(fileSystem.Open("/DIR/A.TXT", OpenMode::read, handle), ResultStatus::ok);

	// A file that is open cannot be removed, renamed or truncated, and its directory cannot be removed.
	FR_STATUS(fileSystem.Remove("/DIR/A.TXT"), ResultStatus::deviceOrResourceBusy);
	FR_STATUS(fileSystem.Rename("/DIR/A.TXT", "/DIR/B.TXT"), ResultStatus::deviceOrResourceBusy);
	FileHandle second;
	FR_STATUS(fileSystem.Open("/DIR/A.TXT", OpenMode::write | OpenMode::truncate, second), ResultStatus::deviceOrResourceBusy);
	FR_STATUS(fileSystem.RemoveDirectory("/DIR"), ResultStatus::deviceOrResourceBusy);

	FR_STATUS(fileSystem.Close(handle), ResultStatus::ok);
	FR_STATUS(fileSystem.RemoveDirectory("/DIR"), ResultStatus::directoryNotEmpty);
	FR_STATUS(fileSystem.Remove("/DIR/A.TXT"), ResultStatus::ok);
	FR_STATUS(fileSystem.RemoveDirectory("/DIR"), ResultStatus::ok);

	FR_STATUS(fileSystem.Open("/ROOT.TXT", OpenMode::read, handle), ResultStatus::ok);
	FR_STATUS(fileSystem.Remove("/ROOT.TXT"), ResultStatus::deviceOrResourceBusy);
	FR_STATUS(fileSystem.Rename("/ROOT.TXT", "/OTHER.TXT"), ResultStatus::deviceOrResourceBusy);
	FR_STATUS(fileSystem.Close(handle), ResultStatus::ok);
	FR_STATUS(fileSystem.Remove("/ROOT.TXT"), ResultStatus::ok);
}


void TestLongNameDeleteAndRestart() {
	std::vector<uint8> bytes;
	FatTest::Layout layout = MakeImage(FileSystemType::fat16, 5000,
		{{"LONGFI~1.TXT", "A long name.txt", Text("long"), false, false, false, {}}}, bytes);
	std::size_t root = static_cast<std::size_t>(layout.RootSector()) * layout.bytesPerSector;

	// Deleting the file marks every slot of the set, the first long-name entry included.
	{
		FatTest::Disk disk(512, bytes);
		Fat fileSystem;
		FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FR_STATUS(fileSystem.Remove("/A long name.txt"), ResultStatus::ok);
		FR_EQ(disk.Bytes()[root] & 0xFF, 0xE5);
		FR_EQ(disk.Bytes()[root + 32] & 0xFF, 0xE5);
		FR_EQ(disk.Bytes()[root + 64] & 0xFF, 0xE5);
	}

	// A long-name set that follows an orphan set starts a new one on the 0x40 entry.
	{
		std::vector<uint8> two;
		FatTest::Layout twoLayout = MakeImage(FileSystemType::fat16, 5000,
			{{"ALPHA~1.TXT", "Alpha long name.txt", Text("a"), false, false, false, {}},
			 {"BETA~1.TXT", "Beta long name.txt", Text("b"), false, false, false, {}}}, two);
		std::size_t rootTwo = static_cast<std::size_t>(twoLayout.RootSector()) * twoLayout.bytesPerSector;
		// Slots: 0,1 Alpha LFN, 2 Alpha short, 3,4 Beta LFN, 5 Beta short. The Beta first entry replaces the Alpha short
		// entry, so the Alpha set has no short entry and the Beta set follows it.
		std::copy_n(two.begin() + static_cast<std::ptrdiff_t>(rootTwo + 3 * 32), 32, two.begin() + static_cast<std::ptrdiff_t>(rootTwo + 2 * 32));

		FatTest::Disk disk(512, std::move(two));
		Fat fileSystem;
		FR_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FileHandle handle;
		FR_STATUS(fileSystem.Open("/Beta long name.txt", OpenMode::read, handle), ResultStatus::ok);
		fileSystem.Close(handle);
	}
}
}


int main() {
	TestFirstClusterBounds();
	TestBusyWhileOpen();
	TestLongNameDeleteAndRestart();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d FAT review test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("FAT review tests passed\n");
	return 0;
}
