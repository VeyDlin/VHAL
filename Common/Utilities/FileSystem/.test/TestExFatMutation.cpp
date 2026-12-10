#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include "ExFatImage.h"
#include "FatTestDisk.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>


// Seeded mutation run over the exFAT module: a fixed number of single-byte mutations, each in the boot region, the FAT, the bitmap,
// the up-case table or the root directory of a volume built by ExFatImage.h. Each mutated volume is mounted, listed, stat-ed and read.
// The run checks that the module returns a status for every call, never faults, and returns readOnly from every write call, whatever
// the bytes. It prints the counts and the time. The seed is fixed, so a run is repeatable.


namespace {


using Module = ExFatFileSystem<512, 4, 2, 128, 256>;


constexpr uint32 MutationCount = 3000;
constexpr uint64 Seed = 0x9E3779B97F4A7C15ULL;


int failureCount = 0;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatMutation.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


#define EX_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)


// A small generator with a fixed seed: a 64-bit multiplicative step, the high bits of which are used.
class Random {
public:
	explicit Random(uint64 seedValue) : state(seedValue) {
	}


	uint64 Next() {
		state = state * 6364136223846793005ULL + 1442695040888963407ULL;
		return state >> 16;
	}


private:
	uint64 state;
};


ExFatTest::Image BuildVolume() {
	ExFatTest::Image image(9, 0, 600);
	std::vector<ExFatTest::EntrySpec> entries;

	ExFatTest::EntrySpec readme;
	readme.name = "README.TXT";
	readme.data = std::vector<uint8>{'h', 'i', ' ', 'e', 'x', 'F', 'A', 'T'};
	entries.push_back(readme);

	ExFatTest::EntrySpec fragmented;
	fragmented.name = "FRAG.BIN";
	fragmented.data = std::vector<uint8>(3000, 0x33);
	fragmented.scattered = true;
	entries.push_back(fragmented);

	ExFatTest::EntrySpec contiguous;
	contiguous.name = "CONT.BIN";
	contiguous.data = std::vector<uint8>(2600, 0x44);
	contiguous.contiguous = true;
	entries.push_back(contiguous);

	ExFatTest::EntrySpec directory;
	directory.name = "SUB";
	directory.directory = true;
	ExFatTest::EntrySpec inner;
	inner.name = "INNER.TXT";
	inner.data = std::vector<uint8>{'n', 'e', 's', 't', 'e', 'd'};
	directory.children.push_back(inner);
	entries.push_back(directory);

	image.Build(entries);
	return image;
}


// The byte ranges a mutation may touch: the main boot region, the FAT, and the clusters of the bitmap, the up-case table and the root.
std::vector<std::pair<std::size_t, std::size_t>> Regions(const ExFatTest::Layout& layout) {
	std::vector<std::pair<std::size_t, std::size_t>> regions;
	regions.emplace_back(0, static_cast<std::size_t>(layout.sectorBytes) * 12);
	regions.emplace_back(layout.fatOffsetBytes, static_cast<std::size_t>(layout.fatSectors) * layout.sectorBytes);
	regions.emplace_back(static_cast<std::size_t>(layout.ClusterOffset(layout.bitmapFirstCluster)), layout.clusterBytes);
	regions.emplace_back(static_cast<std::size_t>(layout.ClusterOffset(layout.upCaseFirstCluster)), layout.clusterBytes);
	regions.emplace_back(static_cast<std::size_t>(layout.ClusterOffset(layout.rootFirstCluster)), layout.clusterBytes);
	return regions;
}


// Lists the root and reads every file it names, with the bounds the module enforces. A status is recorded for each call.
void Exercise(Module& fileSystem, uint32& calls) {
	DirectoryHandle directory;
	calls++;
	if (fileSystem.OpenDirectory("/", directory) == ResultStatus::ok) {
		for (uint32 index = 0; index < 64; index++) {
			DirectoryEntry entry;
			std::array<char, 256> name{};
			calls++;
			if (fileSystem.ReadDirectory(directory, entry, name) != ResultStatus::ok) {
				break;
			}

			FileStat stat;
			calls++;
			fileSystem.Stat(std::string_view(name.data()), stat);
		}

		fileSystem.CloseDirectory(directory);
	}

	const std::array<std::string_view, 4> paths = {"/README.TXT", "/FRAG.BIN", "/CONT.BIN", "/SUB/DEEP/INNER.TXT"};
	for (std::string_view path : paths) {
		FileHandle handle;
		calls++;
		if (fileSystem.Open(path, OpenMode::read, handle) != ResultStatus::ok) {
			continue;
		}

		std::array<uint8, 1024> chunk{};
		for (uint32 round = 0; round < 8; round++) {
			std::size_t count = 0;
			calls++;
			if (fileSystem.Read(handle, chunk, count) != ResultStatus::ok || count == 0) {
				break;
			}
		}

		fileSystem.Close(handle);
	}
}


// Every write call of a mounted module must return readOnly, whatever the volume holds.
void CheckWritesAreReadOnly(Module& fileSystem) {
	FileHandle handle;
	ExpectStatus(fileSystem.Open("/NEW.TXT", OpenMode::write | OpenMode::create, handle), ResultStatus::readOnly, "Open for write", __LINE__);
	ExpectStatus(fileSystem.Remove("/README.TXT"), ResultStatus::readOnly, "Remove", __LINE__);
	ExpectStatus(fileSystem.MakeDirectory("/NEWDIR"), ResultStatus::readOnly, "MakeDirectory", __LINE__);
	ExpectStatus(fileSystem.RemoveDirectory("/SUB"), ResultStatus::readOnly, "RemoveDirectory", __LINE__);
	ExpectStatus(fileSystem.Rename("/README.TXT", "/OTHER.TXT"), ResultStatus::readOnly, "Rename", __LINE__);
}
}


int main() {
	ExFatTest::Image image = BuildVolume();
	const std::vector<uint8> pristine = image.Bytes();
	const std::vector<std::pair<std::size_t, std::size_t>> regions = Regions(image.GetLayout());

	Random random(Seed);
	uint32 mounted = 0;
	uint32 refused = 0;
	uint32 calls = 0;
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	for (uint32 index = 0; index < MutationCount; index++) {
		std::vector<uint8> bytes = pristine;
		const std::pair<std::size_t, std::size_t> region = regions[static_cast<std::size_t>(random.Next() % regions.size())];
		const uint32 mutations = 1 + static_cast<uint32>(random.Next() % 3);
		for (uint32 step = 0; step < mutations; step++) {
			const std::size_t target = region.first + static_cast<std::size_t>(random.Next() % region.second);
			bytes[target] = static_cast<uint8>(random.Next());
		}

		FatTest::Disk disk(512, bytes);
		Module fileSystem;
		ResultStatus status = fileSystem.Mount(disk);
		calls++;
		if (status != ResultStatus::ok) {
			refused++;
			continue;
		}

		mounted++;
		Exercise(fileSystem, calls);
		CheckWritesAreReadOnly(fileSystem);
		fileSystem.Unmount();
	}

	const std::chrono::milliseconds::rep elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	std::printf("exFAT mutation run: %llu mutations, %llu mounted, %llu refused, %llu calls, %lld ms\n", static_cast<unsigned long long>(MutationCount), static_cast<unsigned long long>(mounted), static_cast<unsigned long long>(refused), static_cast<unsigned long long>(calls), static_cast<long long>(elapsed));

	if (failureCount != 0) {
		std::printf("exFAT mutation run failed: %d\n", failureCount);
		return 1;
	}

	std::printf("exFAT mutation run passed\n");
	return 0;
}
