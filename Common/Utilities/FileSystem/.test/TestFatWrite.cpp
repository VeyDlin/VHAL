#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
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


// Host tests of the FAT write path: create, write, append, truncate, rename, remove, mkdir and rmdir on the three FAT types.
// Both FAT copies are compared after a write. The power-loss tests cut a write at every step of an operation, remount the
// volume, and require the file to be old or new, never cross-linked.


namespace {


int failureCount = 0;


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatWrite.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatWrite.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestFatWrite.cpp:%d: %s is false\n", line, expression);
	}
}


#define FW_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define FW_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define FW_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)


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


struct Fixture {
	FatTest::Layout layout;
	FatTest::Disk disk;


	Fixture(FileSystemType type, uint32 clusters, std::vector<FatTest::EntrySpec> entries)
		: layout(),
		  disk(512, MakeDisk(layout, type, clusters, std::move(entries))) {
	}


	static std::vector<uint8> MakeDisk(FatTest::Layout& layout, FileSystemType type, uint32 clusters, std::vector<FatTest::EntrySpec> entries) {
		FatTest::Image image(type, 512, 1, clusters);
		image.Build(std::move(entries));
		layout = image.GetLayout();
		return image.Bytes();
	}
};


ResultStatus ReadFile(Fat& fileSystem, std::string_view path, std::vector<uint8>& data) {
	FileHandle handle;
	ResultStatus status = fileSystem.Open(path, OpenMode::read, handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::array<uint8, 1024> buffer{};
	data.clear();
	while (true) {
		std::size_t count = 0;
		status = fileSystem.Read(handle, buffer, count);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (count == 0) {
			break;
		}

		data.insert(data.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(count));
	}

	return fileSystem.Close(handle);
}


ResultStatus WriteFile(Fat& fileSystem, std::string_view path, OpenMode mode, std::span<const uint8> data) {
	FileHandle handle;
	ResultStatus status = fileSystem.Open(path, mode, handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::size_t written = 0;
	status = fileSystem.Write(handle, data, written);
	if (status != ResultStatus::ok) {
		return status;
	}

	return fileSystem.Close(handle);
}


// The cross-link check of the image after a power cut. It follows every chain of every directory entry and marks its clusters;
// a cluster reached twice is a cross-link, and a chain shorter than the file size is a broken chain. The two FAT copies must be
// equal. LFN, label, deleted and dot entries are skipped.
class ChainCheck {
private:
	FatTest::Layout layout;
	const std::vector<uint8>& bytes;
	std::vector<bool> used;
	bool good = true;
	bool copiesMustMatch = true;


public:
	ChainCheck(FatTest::Layout imageLayout, const std::vector<uint8>& imageBytes, bool compareCopies = true)
		: layout(imageLayout), bytes(imageBytes), used(imageLayout.clusterCount + 2, false), copiesMustMatch(compareCopies) {
	}


	bool Run() {
		if (copiesMustMatch) {
			for (uint32 copy = 1; copy < layout.fatCount; copy++) {
				std::size_t first = layout.FatOffset();
				std::size_t other = first + static_cast<std::size_t>(copy) * layout.fatSectors * layout.bytesPerSector;
				std::size_t length = static_cast<std::size_t>(layout.fatSectors) * layout.bytesPerSector;
				if (!std::equal(bytes.begin() + static_cast<std::ptrdiff_t>(first), bytes.begin() + static_cast<std::ptrdiff_t>(first + length), bytes.begin() + static_cast<std::ptrdiff_t>(other))) {
					return false;
				}
			}
		}

		if (layout.type == FileSystemType::fat32) {
			return VisitDirectory(layout.rootCluster, true) && good;
		}

		return VisitDirectory(0, false) && good;
	}


private:
	uint32 FatValue(uint32 cluster) {
		std::size_t base = layout.FatOffset();
		if (layout.type == FileSystemType::fat12) {
			std::size_t offset = base + cluster + cluster / 2;
			uint16 pair = static_cast<uint16>(bytes[offset] | (static_cast<uint16>(bytes[offset + 1]) << 8));
			return (cluster & 1) != 0 ? (pair >> 4) : (pair & 0x0FFF);
		}

		if (layout.type == FileSystemType::fat16) {
			return static_cast<uint16>(bytes[base + static_cast<std::size_t>(cluster) * 2] | (static_cast<uint16>(bytes[base + static_cast<std::size_t>(cluster) * 2 + 1]) << 8));
		}

		return (static_cast<uint32>(bytes[base + static_cast<std::size_t>(cluster) * 4])
			| (static_cast<uint32>(bytes[base + static_cast<std::size_t>(cluster) * 4 + 1]) << 8)
			| (static_cast<uint32>(bytes[base + static_cast<std::size_t>(cluster) * 4 + 2]) << 16)
			| (static_cast<uint32>(bytes[base + static_cast<std::size_t>(cluster) * 4 + 3]) << 24)) & 0x0FFFFFFF;
	}


	bool IsEnd(uint32 value) const {
		return value >= (layout.type == FileSystemType::fat12 ? 0xFF8 : layout.type == FileSystemType::fat16 ? 0xFFF8 : 0x0FFFFFF8);
	}


	// Follows a chain to its end and marks every cluster. needed is the number of clusters the file size requires.
	bool VisitChain(uint32 first, uint32 needed, uint32 depth) {
		if (first < 2 || first > layout.MaxCluster()) {
			return needed == 0;
		}

		uint32 cluster = first;
		uint32 count = 0;
		while (true) {
			if (cluster < 2 || cluster > layout.MaxCluster() || depth > layout.clusterCount) {
				return false;
			}

			if (used[cluster]) {
				return false;
			}

			used[cluster] = true;
			count++;
			uint32 value = FatValue(cluster);
			if (IsEnd(value)) {
				break;
			}

			if (value < 2 || value > layout.MaxCluster()) {
				return false;
			}

			cluster = value;
			depth++;
		}

		return count >= needed;
	}


	bool VisitDirectory(uint32 firstCluster, bool fixedRoot) {
		if (!fixedRoot && !VisitChain(firstCluster, 0, 0)) {
			return false;
		}

		uint32 cluster = firstCluster;
		uint32 entryIndex = 0;
		uint32 totalEntries = fixedRoot ? layout.rootEntries : layout.clusterBytes / 32;
		std::size_t sector = 0;
		std::size_t offset = 0;

		while (true) {
			if (fixedRoot) {
				uint32 byteOffset = entryIndex * 32;
				if (byteOffset >= layout.rootDirSectors * layout.bytesPerSector) {
					break;
				}

				sector = static_cast<std::size_t>(layout.RootSector()) * layout.bytesPerSector + byteOffset;
			} else {
				if (entryIndex >= totalEntries) {
					uint32 value = FatValue(cluster);
					if (IsEnd(value)) {
						break;
					}

					if (value < 2 || value > layout.MaxCluster()) {
						return false;
					}

					cluster = value;
					entryIndex = 0;
					continue;
				}

				sector = static_cast<std::size_t>(layout.DataSector(cluster, entryIndex * 32 / layout.bytesPerSector)) * layout.bytesPerSector + (entryIndex * 32) % layout.bytesPerSector;
			}

			offset = sector;
			uint8 first = bytes[offset];
			if (first == 0x00) {
				break;
			}

			if (first != 0xE5) {
				uint8 attributes = bytes[offset + 11];
				bool longName = attributes == 0x0F;
				bool label = (attributes & 0x08) != 0;
				bool directory = (attributes & 0x10) != 0;
				bool dot = first == '.' && (bytes[offset + 1] == ' ' || bytes[offset + 1] == '.');
				if (!longName && !label && !dot) {
					uint32 firstBlock = (static_cast<uint32>(bytes[offset + 20] | (static_cast<uint16>(bytes[offset + 21]) << 8)) << 16)
						| static_cast<uint32>(bytes[offset + 26] | (static_cast<uint16>(bytes[offset + 27]) << 8));
					uint32 size = static_cast<uint32>(bytes[offset + 28]) | (static_cast<uint32>(bytes[offset + 29]) << 8)
						| (static_cast<uint32>(bytes[offset + 30]) << 16) | (static_cast<uint32>(bytes[offset + 31]) << 24);
					if (directory) {
						if (!VisitDirectory(firstBlock, false)) {
							return false;
						}
					} else {
						uint32 needed = size == 0 ? 0 : (size + layout.ClusterBytes() - 1) / layout.ClusterBytes();
						if (!VisitChain(firstBlock, needed, 0)) {
							return false;
						}
					}
				}
			}

			entryIndex++;
			depthGuard++;
			if (depthGuard > layout.clusterCount * (layout.clusterBytes / 32) + layout.rootEntries) {
				return false;
			}
		}

		return true;
	}


	uint32 depthGuard = 0;
};


bool AcceptsContent(Fat& fileSystem, std::string_view path, std::string_view oldContent, std::string_view newContent) {
	std::vector<uint8> data;
	if (ReadFile(fileSystem, path, data) != ResultStatus::ok) {
		return false;
	}

	std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
	return text == oldContent || text == newContent;
}


// Runs one operation at every write cut of a fresh image, remounts the image, and checks the content and the chains.
void CutEveryWrite(FileSystemType type, uint32 clusters, std::vector<FatTest::EntrySpec> entries, const std::function<void(Fat&)>& operation, const std::function<bool(Fat&)>& acceptable) {
	uint32 cleanWrites = 0;
	{
		Fixture clean(type, clusters, entries);
		Fat fileSystem;
		FW_STATUS(fileSystem.Mount(clean.disk), ResultStatus::ok);
		operation(fileSystem);
		cleanWrites = clean.disk.WriteCount();
	}

	for (uint32 cut = 0; cut <= cleanWrites; cut++) {
		Fixture fixture(type, clusters, entries);
		Fat fileSystem;
		FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);
		fixture.disk.SetCutAfter(cut);
		operation(fileSystem);

		Fat remounted;
		FW_STATUS(remounted.Mount(fixture.disk), ResultStatus::ok);
		FW_TRUE(acceptable(remounted));

		ChainCheck check(fixture.layout, fixture.disk.Bytes(), false);
		bool chains = check.Run();
		if (!chains) {
			std::fprintf(stderr, "chain check failed at cut %u of %u\n", static_cast<unsigned>(cut), static_cast<unsigned>(cleanWrites));
		}

		FW_TRUE(chains);
	}
}


void TestCreateWriteEveryType() {
	const FileSystemType types[3] = {FileSystemType::fat12, FileSystemType::fat16, FileSystemType::fat32};
	const uint32 clusterCounts[3] = {300, 5000, 66000};
	std::vector<uint8> content = Text("content written through the module");

	for (uint32 index = 0; index < 3; index++) {
		Fixture fixture(types[index], clusterCounts[index], {});
		Fat fileSystem;
		FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);
		FW_STATUS(WriteFile(fileSystem, "/NEW.TXT", OpenMode::read | OpenMode::write | OpenMode::create, content), ResultStatus::ok);
		FW_STATUS(fileSystem.Unmount(), ResultStatus::ok);

		Fat remounted;
		FW_STATUS(remounted.Mount(fixture.disk), ResultStatus::ok);
		std::vector<uint8> data;
		FW_STATUS(ReadFile(remounted, "/new.txt", data), ResultStatus::ok);
		FW_EQ(data.size(), content.size());
		FW_EQ(std::equal(data.begin(), data.end(), content.begin()), 1);

		FileStat stat;
		FW_STATUS(remounted.Stat("/NEW.TXT", stat), ResultStatus::ok);
		FW_EQ(stat.size, content.size());
	}
}


void TestAppendAndTruncate() {
	Fixture fixture(FileSystemType::fat16, 5000, {{"OLD.TXT", "", Text("old"), false, false, false, {}}});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	std::vector<uint8> more = Text(" more");
	FW_STATUS(WriteFile(fileSystem, "/old.txt", OpenMode::write | OpenMode::append, more), ResultStatus::ok);

	std::vector<uint8> data;
	FW_STATUS(ReadFile(fileSystem, "/OLD.TXT", data), ResultStatus::ok);
	FW_EQ(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == "old more", 1);

	FileHandle handle;
	FW_STATUS(fileSystem.Open("/OLD.TXT", OpenMode::write | OpenMode::truncate, handle), ResultStatus::ok);
	FW_STATUS(fileSystem.Close(handle), ResultStatus::ok);

	FW_STATUS(ReadFile(fileSystem, "/OLD.TXT", data), ResultStatus::ok);
	FW_EQ(data.size(), 0);

	FW_STATUS(WriteFile(fileSystem, "/OLD.TXT", OpenMode::write, Text("fresh")), ResultStatus::ok);
	FW_STATUS(ReadFile(fileSystem, "/OLD.TXT", data), ResultStatus::ok);
	FW_EQ(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == "fresh", 1);
}


void TestLongNameCreateAndRename() {
	Fixture fixture(FileSystemType::fat16, 5000, {{"OLD.TXT", "", Text("data"), false, false, false, {}}});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	FW_STATUS(WriteFile(fileSystem, "/A long new name.txt", OpenMode::write | OpenMode::create, Text("new")), ResultStatus::ok);

	DirectoryHandle directory;
	FW_STATUS(fileSystem.OpenDirectory("/", directory), ResultStatus::ok);
	DirectoryEntry entry;
	std::array<char, 64> name{};
	bool foundLong = false;
	while (fileSystem.ReadDirectory(directory, entry, name) == ResultStatus::ok) {
		if (std::string_view(name.data()) == "A long new name.txt") {
			foundLong = true;
		}
	}

	FW_TRUE(foundLong);
	FW_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);

	FW_STATUS(fileSystem.Rename("/A long new name.txt", "/Another long name.txt"), ResultStatus::ok);
	FileHandle handle;
	FW_STATUS(fileSystem.Open("/A long new name.txt", OpenMode::read, handle), ResultStatus::noSuchFileOrDirectory);
	std::vector<uint8> data;
	FW_STATUS(ReadFile(fileSystem, "/Another long name.txt", data), ResultStatus::ok);
	FW_EQ(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == "new", 1);

	FW_STATUS(fileSystem.Rename("/Another long name.txt", "/OLD.TXT"), ResultStatus::fileExists);
	FW_STATUS(fileSystem.Rename("/missing.txt", "/x.txt"), ResultStatus::noSuchFileOrDirectory);
}


void TestSubdirectories() {
	Fixture fixture(FileSystemType::fat16, 5000, {});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	FW_STATUS(fileSystem.MakeDirectory("/DIR"), ResultStatus::ok);
	FW_STATUS(fileSystem.MakeDirectory("/DIR"), ResultStatus::fileExists);
	FW_STATUS(WriteFile(fileSystem, "/DIR/FILE.TXT", OpenMode::write | OpenMode::create, Text("inside")), ResultStatus::ok);

	std::vector<uint8> data;
	FW_STATUS(ReadFile(fileSystem, "/dir/file.txt", data), ResultStatus::ok);
	FW_EQ(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == "inside", 1);

	FW_STATUS(fileSystem.RemoveDirectory("/DIR"), ResultStatus::directoryNotEmpty);
	FW_STATUS(fileSystem.Remove("/DIR/FILE.TXT"), ResultStatus::ok);
	FW_STATUS(fileSystem.RemoveDirectory("/dir"), ResultStatus::ok);

	FileStat stat;
	FW_STATUS(fileSystem.Stat("/DIR", stat), ResultStatus::noSuchFileOrDirectory);
}


void TestRemoveFile() {
	Fixture fixture(FileSystemType::fat16, 5000, {{"GONE.TXT", "", Pattern(3000, 3), false, false, false, {}}});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	FileStat before;
	FW_STATUS(fileSystem.Stat("/GONE.TXT", before), ResultStatus::ok);
	FW_EQ(before.size, 3000);

	FW_STATUS(fileSystem.Remove("/GONE.TXT"), ResultStatus::ok);
	FW_STATUS(fileSystem.Stat("/GONE.TXT", before), ResultStatus::noSuchFileOrDirectory);

	Fat remounted;
	FW_STATUS(remounted.Mount(fixture.disk), ResultStatus::ok);
	ChainCheck check(fixture.layout, fixture.disk.Bytes());
	FW_TRUE(check.Run());
}


void TestWriteAcrossClusters() {
	std::vector<uint8> content = Pattern(300 * 512, 5);
	Fixture fixture(FileSystemType::fat16, 5000, {});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);
	FW_STATUS(WriteFile(fileSystem, "/CHAIN.BIN", OpenMode::write | OpenMode::create, content), ResultStatus::ok);

	std::vector<uint8> data;
	FW_STATUS(ReadFile(fileSystem, "/CHAIN.BIN", data), ResultStatus::ok);
	FW_EQ(data.size(), content.size());
	FW_EQ(std::equal(data.begin(), data.end(), content.begin()), 1);
	ChainCheck check(fixture.layout, fixture.disk.Bytes());
	FW_TRUE(check.Run());
}


void TestFsInfoHintsAreChecked() {
	Fixture fixture(FileSystemType::fat32, 66000, {});
	std::vector<uint8>& image = fixture.disk.Bytes();
	// The FSInfo sector is reserved sector 1: free count at 488, next free at 492. The count is zero, which the volume cannot have
	// once the write takes a cluster, and the next free hint is 0xFFFFFFFF, which names no cluster. The mount takes the plausible count
	// and ignores the implausible hint, so the write must still succeed.
	image[512 + 488] = 0;
	image[512 + 489] = 0;
	image[512 + 490] = 0;
	image[512 + 491] = 0;
	image[512 + 492] = 0xFF;
	image[512 + 493] = 0xFF;
	image[512 + 494] = 0xFF;
	image[512 + 495] = 0xFF;

	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);
	FW_STATUS(WriteFile(fileSystem, "/INFO.TXT", OpenMode::write | OpenMode::create, Text("despite the hint")), ResultStatus::ok);

	std::vector<uint8> data;
	FW_STATUS(ReadFile(fileSystem, "/INFO.TXT", data), ResultStatus::ok);
	FW_EQ(data.size(), std::string_view("despite the hint").size());
}


void TestPowerCutAppend() {
	CutEveryWrite(FileSystemType::fat16, 5000, {{"OLD.TXT", "", Text("old"), false, false, false, {}}},
		[](Fat& fileSystem) {
			FileHandle handle;
			if (fileSystem.Open("/OLD.TXT", OpenMode::write | OpenMode::append, handle) == ResultStatus::ok) {
				std::array<uint8, 5> more = {' ', 'm', 'o', 'r', 'e'};
				std::size_t written = 0;
				fileSystem.Write(handle, more, written);
				fileSystem.Close(handle);
			}
		},
		[](Fat& fileSystem) {
			return AcceptsContent(fileSystem, "/OLD.TXT", "old", "old more");
		});
}


void TestPowerCutTruncate() {
	CutEveryWrite(FileSystemType::fat16, 5000, {{"OLD.TXT", "", Pattern(2000, 9), false, false, false, {}}},
		[](Fat& fileSystem) {
			FileHandle handle;
			if (fileSystem.Open("/OLD.TXT", OpenMode::write | OpenMode::truncate, handle) == ResultStatus::ok) {
				fileSystem.Close(handle);
			}
		},
		[](Fat& fileSystem) {
			std::vector<uint8> data;
			if (ReadFile(fileSystem, "/OLD.TXT", data) != ResultStatus::ok) {
				return false;
			}

			return data.empty() || data.size() == 2000;
		});
}


void TestPowerCutWriteToEmpty() {
	CutEveryWrite(FileSystemType::fat16, 5000, {{"EMPTY.TXT", "", std::vector<uint8>(), false, false, false, {}}},
		[](Fat& fileSystem) {
			FileHandle handle;
			if (fileSystem.Open("/EMPTY.TXT", OpenMode::write, handle) == ResultStatus::ok) {
				std::array<uint8, 7> text = {'n', 'e', 'w', ' ', 'd', 'a', 't'};
				std::size_t written = 0;
				fileSystem.Write(handle, text, written);
				fileSystem.Close(handle);
			}
		},
		[](Fat& fileSystem) {
			return AcceptsContent(fileSystem, "/EMPTY.TXT", "", "new dat");
		});
}


void TestPowerCutCreate() {
	CutEveryWrite(FileSystemType::fat16, 5000, {},
		[](Fat& fileSystem) {
			FileHandle handle;
			if (fileSystem.Open("/NEW.TXT", OpenMode::read | OpenMode::write | OpenMode::create, handle) == ResultStatus::ok) {
				std::array<uint8, 3> text = {'n', 'e', 'w'};
				std::size_t written = 0;
				fileSystem.Write(handle, text, written);
				fileSystem.Close(handle);
			}
		},
		[](Fat& fileSystem) {
			FileHandle handle;
			ResultStatus status = fileSystem.Open("/NEW.TXT", OpenMode::read, handle);
			if (status == ResultStatus::noSuchFileOrDirectory) {
				return true;
			}

			if (status != ResultStatus::ok) {
				return false;
			}

			fileSystem.Close(handle);
			return AcceptsContent(fileSystem, "/NEW.TXT", "", "new");
		});
}


void TestDirectoryGrows() {
	Fixture fixture(FileSystemType::fat16, 5000, {});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);
	FW_STATUS(fileSystem.MakeDirectory("/MANY"), ResultStatus::ok);

	// Each name has two long-name entries and one short entry, so eight files need more slots than one 512-byte cluster
	// (16 slots) holds after the dot entries.
	for (uint32 index = 0; index < 8; index++) {
		std::string path = "/MANY/A long name " + std::to_string(index) + ".txt";
		std::string text = "file " + std::to_string(index);
		FW_STATUS(WriteFile(fileSystem, path, OpenMode::write | OpenMode::create, Text(text)), ResultStatus::ok);
	}

	for (uint32 index = 0; index < 8; index++) {
		std::string path = "/MANY/A long name " + std::to_string(index) + ".txt";
		std::vector<uint8> data;
		FW_STATUS(ReadFile(fileSystem, path, data), ResultStatus::ok);
		std::string expected = "file " + std::to_string(index);
		FW_EQ(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == expected, 1);
	}

	DirectoryHandle directory;
	FW_STATUS(fileSystem.OpenDirectory("/MANY", directory), ResultStatus::ok);
	DirectoryEntry entry;
	std::array<char, 64> name{};
	uint32 count = 0;
	while (fileSystem.ReadDirectory(directory, entry, name) == ResultStatus::ok) {
		count++;
	}

	FW_EQ(count, 8);
	FW_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);

	ChainCheck check(fixture.layout, fixture.disk.Bytes());
	FW_TRUE(check.Run());
}


void TestReadOnlyBuild() {
	FatFileSystem<512, 4, 2, 128, 256, false> fileSystem;
	Fixture fixture(FileSystemType::fat16, 5000, {{"A.TXT", "", Text("a"), false, false, false, {}}});
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	FileHandle handle;
	FW_STATUS(fileSystem.Open("/A.TXT", OpenMode::write, handle), ResultStatus::readOnly);
	FW_STATUS(fileSystem.Remove("/A.TXT"), ResultStatus::readOnly);
	FW_STATUS(fileSystem.MakeDirectory("/DIR"), ResultStatus::readOnly);
	FW_STATUS(fileSystem.Rename("/A.TXT", "/B.TXT"), ResultStatus::readOnly);
}


void TestStaleHandleAfterRemount() {
	Fixture fixture(FileSystemType::fat16, 5000, {{"A.TXT", "", Text("a"), false, false, false, {}}});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	FileHandle handle;
	FW_STATUS(fileSystem.Open("/A.TXT", OpenMode::read, handle), ResultStatus::ok);
	FW_STATUS(fileSystem.Unmount(), ResultStatus::ok);
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	std::array<uint8, 4> data{};
	std::size_t count = 0;
	FW_STATUS(fileSystem.Read(handle, data, count), ResultStatus::badFileNumber);
}


// The names of the root directory, in the order of the listing.
std::vector<std::string> ListRoot(Fat& fileSystem) {
	std::vector<std::string> names;
	DirectoryHandle directory;
	if (fileSystem.OpenDirectory("/", directory) != ResultStatus::ok) {
		return names;
	}

	DirectoryEntry entry;
	std::array<char, 256> name{};
	while (fileSystem.ReadDirectory(directory, entry, name) == ResultStatus::ok) {
		names.push_back(std::string(name.data()));
	}

	FW_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);
	return names;
}


// Names that are not well-formed UTF-8 (RFC 3629, section 3): an overlong slash, an overlong U+0000, an encoded surrogate, a code
// point above U+10FFFF, and a sequence cut at the end. Each is refused with invalidParameter, and the root keeps its entries.
void TestInvalidUtf8NamesAreRefused() {
	const std::array<std::string_view, 5> names = {
		"/a\xC0\xAF.txt",
		"/a\xE0\x80\x80.txt",
		"/a\xED\xA0\x80.txt",
		"/a\xF4\x90\x80\x80.txt",
		"/ab\xE2\x82",
	};

	Fixture fixture(FileSystemType::fat16, 5000, {{"OLD.TXT", "", Text("data"), false, false, false, {}}});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);
	const std::vector<std::string> before = ListRoot(fileSystem);

	for (std::string_view name : names) {
		FileHandle handle;
		FW_STATUS(fileSystem.Open(name, OpenMode::write | OpenMode::create, handle), ResultStatus::invalidParameter);
	}

	FW_EQ(ListRoot(fileSystem) == before, 1);
	FW_EQ(before.size(), 1);
}


// Valid 2-, 3- and 4-byte names are created, read back and listed with the same UTF-8 text.
void TestValidUtf8NamesCreateAndList() {
	const std::array<std::string_view, 3> names = {
		"/caf\xC3\xA9.txt",
		"/\xE2\x82\xAC.txt",
		"/\xF0\x9F\x98\x80.txt",
	};

	Fixture fixture(FileSystemType::fat16, 5000, {});
	Fat fileSystem;
	FW_STATUS(fileSystem.Mount(fixture.disk), ResultStatus::ok);

	for (std::string_view name : names) {
		FW_STATUS(WriteFile(fileSystem, name, OpenMode::write | OpenMode::create, Text("valid")), ResultStatus::ok);
	}

	for (std::string_view name : names) {
		std::vector<uint8> data;
		FW_STATUS(ReadFile(fileSystem, name, data), ResultStatus::ok);
		FW_EQ(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == "valid", 1);
	}

	const std::vector<std::string> listed = ListRoot(fileSystem);
	FW_EQ(listed.size(), names.size());
	for (std::string_view name : names) {
		FW_TRUE(std::find(listed.begin(), listed.end(), std::string(name.substr(1))) != listed.end());
	}
}
}


int main() {
	TestCreateWriteEveryType();
	TestAppendAndTruncate();
	TestLongNameCreateAndRename();
	TestSubdirectories();
	TestRemoveFile();
	TestWriteAcrossClusters();
	TestFsInfoHintsAreChecked();
	TestPowerCutAppend();
	TestPowerCutTruncate();
	TestPowerCutWriteToEmpty();
	TestPowerCutCreate();
	TestDirectoryGrows();
	TestReadOnlyBuild();
	TestStaleHandleAfterRemount();
	TestInvalidUtf8NamesAreRefused();
	TestValidUtf8NamesCreateAndList();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d FAT write test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("FAT write tests passed\n");
	return 0;
}
