#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include "ExFatImage.h"
#include "FatTestDisk.h"
#include <array>
#include <cstdio>
#include <vector>


// The cost of a directory listing and a file lookup does not depend on the file's cluster count. Two volumes are built with the same
// directory and differ only in the size of one file: a file of 4 clusters, and a file of 2000 clusters, each in a FAT chain. The
// listing and the lookup of that file are counted in device reads on each volume, and the counts must be equal. A parse that walked
// the chain of each file would read the FAT once per cluster of the large file, and its count would grow with the size.


namespace {


using Module = ExFatFileSystem<512, 4, 2, 128, 256>;


constexpr uint32 SmallClusters = 4;
constexpr uint32 LargeClusters = 2000;
constexpr uint32 ClusterBytes = 512;


int failureCount = 0;


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestExFatCost.cpp:%d: %s is false\n", line, expression);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatCost.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


#define EX_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)
#define EX_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)


// A volume with a 512-byte sector and cluster, a small note, and BIG.BIN of the given number of clusters, in a FAT chain.
std::vector<uint8> BuildVolume(uint32 clusters) {
	ExFatTest::Image image(9, 0, 4096);
	std::vector<ExFatTest::EntrySpec> entries;

	ExFatTest::EntrySpec note;
	note.name = "NOTE.TXT";
	note.data = std::vector<uint8>(10, 'n');
	entries.push_back(note);

	ExFatTest::EntrySpec big;
	big.name = "BIG.BIN";
	big.data = std::vector<uint8>(static_cast<std::size_t>(clusters) * ClusterBytes, 0x6B);
	entries.push_back(big);

	image.Build(entries);
	return image.Bytes();
}


// Mounts the volume, then lists the root and looks BIG.BIN up, and returns the device reads of that work alone.
uint32 ReadsOfListAndLookup(const std::vector<uint8>& bytes, uint64 expectedSize) {
	FatTest::Disk disk(512, bytes);
	Module fileSystem;
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	disk.ClearLogs();
	DirectoryHandle directory;
	EX_STATUS(fileSystem.OpenDirectory("/", directory), ResultStatus::ok);
	uint32 listed = 0;
	while (true) {
		DirectoryEntry entry;
		std::array<char, 64> name{};
		if (fileSystem.ReadDirectory(directory, entry, name) != ResultStatus::ok) {
			break;
		}

		listed++;
	}

	EX_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);
	EX_TRUE(listed == 2);

	FileStat stat;
	EX_STATUS(fileSystem.Stat("/BIG.BIN", stat), ResultStatus::ok);
	EX_TRUE(stat.size == expectedSize);

	FileHandle handle;
	EX_STATUS(fileSystem.Open("/BIG.BIN", OpenMode::read, handle), ResultStatus::ok);
	EX_STATUS(fileSystem.Close(handle), ResultStatus::ok);

	return disk.ReadsIn(0, disk.GetBlockCount());
}


void TestListAndLookupCostIsIndependentOfChainLength() {
	const std::vector<uint8> small = BuildVolume(SmallClusters);
	const std::vector<uint8> large = BuildVolume(LargeClusters);

	const uint32 smallReads = ReadsOfListAndLookup(small, static_cast<uint64>(SmallClusters) * ClusterBytes);
	const uint32 largeReads = ReadsOfListAndLookup(large, static_cast<uint64>(LargeClusters) * ClusterBytes);

	std::printf("exFAT list and lookup device reads: %llu clusters %llu, %llu clusters %llu\n", static_cast<unsigned long long>(SmallClusters), static_cast<unsigned long long>(smallReads), static_cast<unsigned long long>(LargeClusters), static_cast<unsigned long long>(largeReads));
	EX_TRUE(smallReads > 0);
	EX_TRUE(smallReads == largeReads);
}
}


int main() {
	TestListAndLookupCostIsIndependentOfChainLength();

	if (failureCount != 0) {
		std::printf("exFAT listing cost tests failed: %d\n", failureCount);
		return 1;
	}

	std::printf("exFAT listing cost tests passed\n");
	return 0;
}
