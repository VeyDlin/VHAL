#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include "FatImage.h"
#include "FatTestDisk.h"
#include <array>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <random>


// The seeded mutation test: a valid FAT12 image, then a few thousand mutations of its boot sector, its FAT and its
// directories. Every mutated image is mounted, and when it mounts the root is listed, each entry is stat'ed and each file is
// read, all with bounded buffers. The test requires only that the module returns and stays inside its buffers; the sanitizer
// configuration checks the second part. The seed and the iteration count are fixed, so a failure is reproducible.

namespace {


constexpr uint32 MutationIterations = 2000;
constexpr uint32 MutationSeed = 0x5EED1234u;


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


struct Range {
	std::size_t begin;
	std::size_t length;
};


uint32 NextRandom(std::mt19937& random) {
	return static_cast<uint32>(random());
}


void TestMutation() {
	FatTest::EntrySpec sub;
	sub.shortName = "SUB";
	sub.directory = true;
	sub.children.push_back({"IN.TXT", "", Text("inside"), false, false, false, {}});

	std::vector<FatTest::EntrySpec> entries;
	entries.push_back({"DATA.TXT", "", Pattern(3000, 3), false, false, false, {}});
	entries.push_back({"LONGFI~1.TXT", "A long name.txt", Text("long"), false, false, false, {}});
	entries.push_back(sub);

	FatTest::Image image(FileSystemType::fat12, 512, 1, 300);
	image.Build(std::move(entries));
	const FatTest::Layout layout = image.GetLayout();
	const std::vector<uint8> base = image.Bytes();

	std::array<Range, 4> ranges = {
		Range{0, 512},
		Range{static_cast<std::size_t>(layout.FatOffset()), static_cast<std::size_t>(layout.fatCount) * layout.fatSectors * layout.bytesPerSector},
		Range{static_cast<std::size_t>(layout.RootSector()) * layout.bytesPerSector, static_cast<std::size_t>(layout.rootDirSectors) * layout.bytesPerSector},
		Range{static_cast<std::size_t>(layout.firstDataSector) * layout.bytesPerSector, std::min<std::size_t>(8 * layout.ClusterBytes(), base.size() - static_cast<std::size_t>(layout.firstDataSector) * layout.bytesPerSector)}};

	std::mt19937 random(MutationSeed);
	uint32 mounted = 0;

	for (uint32 iteration = 0; iteration < MutationIterations; iteration++) {
		std::vector<uint8> bytes = base;
		uint32 flips = 1 + NextRandom(random) % 8;
		for (uint32 flip = 0; flip < flips; flip++) {
			const Range& range = ranges[NextRandom(random) % ranges.size()];
			if (range.length == 0) {
				continue;
			}

			std::size_t offset = range.begin + NextRandom(random) % range.length;
			bytes[offset] = static_cast<uint8>(bytes[offset] ^ (1u << (NextRandom(random) % 8)));
		}

		FatTest::Disk disk(512, std::move(bytes));
		FatFileSystem<4096, 4, 2, 128, 256, true> fileSystem;
		ResultStatus status = fileSystem.Mount(disk);
		if (status != ResultStatus::ok) {
			continue;
		}

		mounted++;
		std::array<char, 32> mutationName{};
		bool haveMutationFile = false;
		DirectoryHandle directory;
		if (fileSystem.OpenDirectory("/", directory) == ResultStatus::ok) {
			DirectoryEntry entry;
			std::array<char, 32> name{};
			for (uint32 count = 0; count < 16; count++) {
				status = fileSystem.ReadDirectory(directory, entry, name);
				if (status != ResultStatus::ok) {
					break;
				}

				if (name[0] == 0) {
					continue;
				}

				FileStat stat;
				if (fileSystem.Stat(std::string_view(name.data()), stat) != ResultStatus::ok || stat.isDirectory) {
					continue;
				}

				if (!haveMutationFile) {
					mutationName = name;
					haveMutationFile = true;
				}

				FileHandle file;
				if (fileSystem.Open(std::string_view(name.data()), OpenMode::read, file) == ResultStatus::ok) {
					std::array<uint8, 1024> buffer{};
					std::size_t bytesRead = 0;
					fileSystem.Read(file, buffer, bytesRead);
					fileSystem.Close(file);
				}
			}

			fileSystem.CloseDirectory(directory);
		}

		// The write, rename and remove paths on the corrupted image. Every call is bounded and every status is ignored; the
		// point is that the module returns and stays inside its buffers.
		if (haveMutationFile) {
			FileHandle file;
			if (fileSystem.Open(std::string_view(mutationName.data()), OpenMode::read | OpenMode::write, file) == ResultStatus::ok) {
				std::array<uint8, 8> data = {1, 2, 3, 4, 5, 6, 7, 8};
				std::size_t written = 0;
				fileSystem.Write(file, data, written);
				fileSystem.Close(file);
			}

			if (fileSystem.Rename(std::string_view(mutationName.data()), "/MUT.TXT") == ResultStatus::ok) {
				fileSystem.Remove("/MUT.TXT");
			} else {
				fileSystem.Remove(std::string_view(mutationName.data()));
			}

			fileSystem.MakeDirectory("/MUTDIR");
			fileSystem.RemoveDirectory("/MUTDIR");
		}

		DirectoryHandle subDirectory;
		if (fileSystem.OpenDirectory("/SUB", subDirectory) == ResultStatus::ok) {
			DirectoryEntry entry;
			std::array<char, 32> name{};
			for (uint32 count = 0; count < 8; count++) {
				if (fileSystem.ReadDirectory(subDirectory, entry, name) != ResultStatus::ok) {
					break;
				}
			}

			fileSystem.CloseDirectory(subDirectory);
		}

		FileHandle subFile;
		if (fileSystem.Open("/SUB/IN.TXT", OpenMode::read | OpenMode::write, subFile) == ResultStatus::ok) {
			std::array<uint8, 4> data = {9, 10, 11, 12};
			std::size_t written = 0;
			fileSystem.Write(subFile, data, written);
			fileSystem.Close(subFile);
			if (fileSystem.Rename("/SUB/IN.TXT", "/SUB/MUT.TXT") == ResultStatus::ok) {
				fileSystem.Remove("/SUB/MUT.TXT");
			}
		}
	}

	std::printf("mutation test: %u of %u images mounted\n", static_cast<unsigned>(mounted), static_cast<unsigned>(MutationIterations));
}
}


int main() {
	TestMutation();
	std::printf("mutation tests passed\n");
	return 0;
}
