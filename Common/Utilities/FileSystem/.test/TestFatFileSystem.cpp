#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RamBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Fat12ImageBuilder.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include "FatImage.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// Host tests of the FAT read path: the three FAT types, a cluster chain that crosses a FAT sector, long names with a good and
// a corrupted checksum, a deleted entry, a 4096-byte sector, the builder's FAT12 image mounted read-only, the directory
// listing, seek and a removed medium. The images are built by FatImage.h, which writes the bytes directly and does not use
// the module.


namespace {


int failureCount = 0;


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatFileSystem.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatFileSystem.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectType(FileSystemType actual, FileSystemType expected, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatFileSystem.cpp:%d: the type is %u, expected %u\n", line, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


#define FAT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define FAT_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define FAT_TYPE(actual, expected) ExpectType(actual, expected, __LINE__)


using Fat = FatFileSystem<512, 4, 2, 128, 256, true>;


// One read of the medium: the first block and the byte count.
struct ReadRecord {
	uint32 firstBlock;
	std::size_t bytes;
};


// An in-memory medium with a removable card and a write cut for the power-loss tests. A read or write of a removed medium is
// notExist, as IBlockDevice says. Every read is logged, so a test can count the device reads of the data area.
class TestDisk : public IBlockDevice {
private:
	uint32 blockSize;
	uint32 blockCount;
	std::vector<uint8> bytes;
	bool present = true;
	bool readOnly = false;
	uint32 writeCount = 0;
	uint32 cutAfter = 0;
	bool cut = false;
	std::vector<ReadRecord> readLog;


public:
	TestDisk(uint32 size, std::vector<uint8> image) : blockSize(size), blockCount(static_cast<uint32>(image.size() / size)), bytes(std::move(image)) {
	}


	uint32 GetBlockSize() const override {
		return blockSize;
	}


	uint32 GetBlockCount() const override {
		return blockCount;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		readLog.push_back({firstBlock, data.size()});
		std::size_t offset = static_cast<std::size_t>(firstBlock) * blockSize;
		std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(offset), data.size(), data.begin());
		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		if (readOnly) {
			return ResultStatus::readOnly;
		}

		if (cutAfter != 0 && writeCount >= cutAfter) {
			cut = true;
			return ResultStatus::powerFailure;
		}

		std::size_t offset = static_cast<std::size_t>(firstBlock) * blockSize;
		std::copy_n(data.begin(), data.size(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
		writeCount++;
		return ResultStatus::ok;
	}


	ResultStatus Sync() override {
		return ResultStatus::ok;
	}


	ResultStatus IsReadOnly() override {
		return readOnly ? ResultStatus::readOnly : ResultStatus::ok;
	}


	ResultStatus IsPresent() override {
		return present ? ResultStatus::ok : ResultStatus::notExist;
	}


	void SetPresent(bool value) {
		present = value;
	}


	void SetReadOnly(bool value) {
		readOnly = value;
	}


	void SetCutAfter(uint32 writes) {
		cutAfter = writes;
		writeCount = 0;
		cut = false;
	}


	uint32 WriteCount() const {
		return writeCount;
	}


	bool WasCut() const {
		return cut;
	}


	void ClearReadLog() {
		readLog.clear();
	}


	// The reads that start at or after firstDataBlock: the file data, since the FAT and the root directory lie before it.
	uint32 DataReadCount(uint32 firstDataBlock) const {
		uint32 count = 0;
		for (const ReadRecord& record : readLog) {
			if (record.firstBlock >= firstDataBlock) {
				count++;
			}
		}

		return count;
	}


	std::size_t LargestDataRead(uint32 firstDataBlock) const {
		std::size_t largest = 0;
		for (const ReadRecord& record : readLog) {
			if (record.firstBlock >= firstDataBlock && record.bytes > largest) {
				largest = record.bytes;
			}
		}

		return largest;
	}
};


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


std::vector<uint8> BuildImage(FatTest::Layout& layout, FileSystemType type, uint32 bytesPerSector, uint32 sectorsPerCluster, uint32 clusterCount, std::vector<FatTest::EntrySpec> entries) {
	FatTest::Image image(type, bytesPerSector, sectorsPerCluster, clusterCount);
	image.Build(std::move(entries));
	layout = image.GetLayout();
	return image.Bytes();
}


template<typename Module>
void ReadWhole(Module& fileSystem, std::string_view path, std::vector<uint8>& data) {
	FileHandle handle;
	FAT_STATUS(fileSystem.Open(path, OpenMode::read, handle), ResultStatus::ok);

	std::array<uint8, 1024> buffer{};
	data.clear();
	while (true) {
		std::size_t count = 0;
		FAT_STATUS(fileSystem.Read(handle, buffer, count), ResultStatus::ok);
		if (count == 0) {
			break;
		}

		data.insert(data.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(count));
	}

	FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);
}


void TestEveryFatType() {
	// The FAT type follows the cluster count: below 4085 is FAT12, below 65525 is FAT16, the rest is FAT32.
	const FileSystemType types[3] = {FileSystemType::fat12, FileSystemType::fat16, FileSystemType::fat32};
	const uint32 clusterCounts[3] = {300, 5000, 66000};
	std::vector<uint8> content = Text("Hello from the FAT volume.\r\n");

	for (uint32 typeIndex = 0; typeIndex < 3; typeIndex++) {
		FileSystemType type = types[typeIndex];
		FatTest::Layout layout{};
		std::vector<uint8> image = BuildImage(layout, type, 512, 1, clusterCounts[typeIndex], {{"HELLO.TXT", "", content, false, false, false, {}}});
		TestDisk disk(512, image);

		Fat fileSystem;
		FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		FAT_TYPE(fileSystem.Type(), type);

		std::vector<uint8> read;
		ReadWhole(fileSystem, "/hello.txt", read);
		FAT_EQ(read.size(), content.size());
		FAT_EQ(std::equal(read.begin(), read.end(), content.begin()), 1);

		FileStat stat;
		FAT_STATUS(fileSystem.Stat("/HELLO.TXT", stat), ResultStatus::ok);
		FAT_EQ(stat.size, content.size());
		FAT_EQ(stat.isDirectory, 0);

		FileHandle handle;
		FAT_STATUS(fileSystem.Open("/hello.txt", OpenMode::read, handle), ResultStatus::ok);
		FAT_STATUS(fileSystem.Seek(handle, 6, SeekOrigin::begin, stat.size), ResultStatus::ok);
		FAT_EQ(stat.size, 6);
		std::array<uint8, 4> part{};
		std::size_t count = 0;
		FAT_STATUS(fileSystem.Read(handle, part, count), ResultStatus::ok);
		FAT_EQ(count, 4);
		FAT_EQ(part[0], 'f');
		FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);
	}
}


void TestClusterChainAcrossFatSector() {
	// FAT12 at 512 bytes per FAT sector holds 341 entries; a 400-cluster chain crosses it. FAT16 crosses at entry 256, and
	// FAT32 at entry 128. The data pattern makes a misread sector visible. The cluster counts keep each volume in its FAT type.
	struct ChainCase {
		FileSystemType type;
		uint32 clusterCount;
		uint32 fileClusters;
	};

	const ChainCase cases[3] = {{FileSystemType::fat12, 600, 400}, {FileSystemType::fat16, 5000, 300}, {FileSystemType::fat32, 66000, 140}};

	for (const ChainCase& chain : cases) {
		std::vector<uint8> content = Pattern(static_cast<std::size_t>(chain.fileClusters) * 512, 7);
		FatTest::Layout layout{};
		std::vector<uint8> image = BuildImage(layout, chain.type, 512, 1, chain.clusterCount, {{"CHAIN.BIN", "", content, false, false, false, {}}});
		TestDisk disk(512, image);

		Fat fileSystem;
		FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

		std::vector<uint8> read;
		ReadWhole(fileSystem, "/chain.bin", read);
		FAT_EQ(read.size(), content.size());
		FAT_EQ(std::equal(read.begin(), read.end(), content.begin()), 1);
	}
}


void TestLongName() {
	std::vector<uint8> content = Text("long name data");
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 512, 1, 5000,
		{{"LONGFI~1.TXT", "A long file name.txt", content, false, false, false, {}}});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	std::vector<uint8> read;
	ReadWhole(fileSystem, "/a LONG file NAME.txt", read);
	FAT_EQ(read.size(), content.size());

	FileStat stat;
	FAT_STATUS(fileSystem.Stat("/A LONG FILE NAME.TXT", stat), ResultStatus::ok);
	FAT_EQ(stat.size, content.size());

	DirectoryHandle directory;
	FAT_STATUS(fileSystem.OpenDirectory("/", directory), ResultStatus::ok);
	DirectoryEntry entry;
	std::array<char, 64> name{};
	FAT_STATUS(fileSystem.ReadDirectory(directory, entry, name), ResultStatus::ok);
	FAT_EQ(entry.nameLength, std::string_view("A long file name.txt").size());
	FAT_EQ(std::string_view(name.data()) == "A long file name.txt", 1);
	FAT_STATUS(fileSystem.ReadDirectory(directory, entry, name), ResultStatus::notFound);
	FAT_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);
}


void TestLongNameChecksumMismatch() {
	std::vector<uint8> content = Text("short name only");
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 512, 1, 5000,
		{{"BADNAM~1.TXT", "Broken name.txt", content, false, false, true, {}}});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/Broken name.txt", OpenMode::read, handle), ResultStatus::noSuchFileOrDirectory);
	FAT_STATUS(fileSystem.Open("/BADNAM~1.TXT", OpenMode::read, handle), ResultStatus::ok);
	FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);

	DirectoryHandle directory;
	FAT_STATUS(fileSystem.OpenDirectory("/", directory), ResultStatus::ok);
	DirectoryEntry entry;
	std::array<char, 64> name{};
	FAT_STATUS(fileSystem.ReadDirectory(directory, entry, name), ResultStatus::ok);
	FAT_EQ(std::string_view(name.data()) == "BADNAM~1.TXT", 1);
	FAT_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);
}


void TestDeletedEntryIsSkipped() {
	std::vector<uint8> content = Text("live");
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat12, 512, 1, 300,
		{{"GONE.TXT", "", Text("gone"), false, true, false, {}}, {"HERE.TXT", "", content, false, false, false, {}}});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/gone.txt", OpenMode::read, handle), ResultStatus::noSuchFileOrDirectory);

	DirectoryHandle directory;
	FAT_STATUS(fileSystem.OpenDirectory("/", directory), ResultStatus::ok);
	DirectoryEntry entry;
	std::array<char, 64> name{};
	FAT_STATUS(fileSystem.ReadDirectory(directory, entry, name), ResultStatus::ok);
	FAT_EQ(std::string_view(name.data()) == "HERE.TXT", 1);
	FAT_STATUS(fileSystem.ReadDirectory(directory, entry, name), ResultStatus::notFound);
	FAT_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);
}


void TestSector4096() {
	std::vector<uint8> content = Pattern(70000, 11);
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 4096, 1, 4100, {{"BIG.BIN", "", content, false, false, false, {}}});
	TestDisk disk(4096, image);

	FatFileSystem<4096, 4, 2, 128, 256, true> fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FAT_TYPE(fileSystem.Type(), FileSystemType::fat16);

	std::vector<uint8> read;
	ReadWhole(fileSystem, "/big.bin", read);
	FAT_EQ(read.size(), content.size());
	FAT_EQ(std::equal(read.begin(), read.end(), content.begin()), 1);
}


using BuilderImage = Fat12Image<+[] {
	return Fat12ImageBuilder()
		.Sectors(128)
		.VolumeLabel("BUILDER")
		.File("readme.txt", "Hello from the builder.\r\n");
}>;


void TestBuilderImageReadOnly() {
	RamBlockDevice<512, 128> disk(BuilderImage::Bytes);

	Fat fileSystem;
	MountOptions options;
	options.readOnly = true;
	FAT_STATUS(fileSystem.Mount(disk, options), ResultStatus::ok);
	FAT_TYPE(fileSystem.Type(), FileSystemType::fat12);

	std::vector<uint8> read;
	ReadWhole(fileSystem, "/README.TXT", read);
	FAT_EQ(read.size(), std::string_view("Hello from the builder.\r\n").size());

	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/readme.txt", OpenMode::read | OpenMode::write, handle), ResultStatus::readOnly);
	FAT_STATUS(fileSystem.Remove("/readme.txt"), ResultStatus::readOnly);

	DirectoryHandle directory;
	FAT_STATUS(fileSystem.OpenDirectory("/", directory), ResultStatus::ok);
	DirectoryEntry entry;
	std::array<char, 64> name{};
	FAT_STATUS(fileSystem.ReadDirectory(directory, entry, name), ResultStatus::ok);
	FAT_EQ(std::string_view(name.data()) == "README.TXT", 1);
	FAT_STATUS(fileSystem.ReadDirectory(directory, entry, name), ResultStatus::notFound);
	FAT_STATUS(fileSystem.CloseDirectory(directory), ResultStatus::ok);
}


void TestDirectoryListing() {
	FatTest::EntrySpec directory;
	directory.shortName = "SUB";
	directory.directory = true;
	directory.children.push_back({"B.TXT", "", Text("inside"), false, false, false, {}});

	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat32, 512, 1, 66000,
		{{"A.TXT", "", Text("root"), false, false, false, {}}, directory});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	DirectoryHandle directoryHandle;
	FAT_STATUS(fileSystem.OpenDirectory("/", directoryHandle), ResultStatus::ok);
	DirectoryEntry entry;
	std::array<char, 64> name{};
	FAT_STATUS(fileSystem.ReadDirectory(directoryHandle, entry, name), ResultStatus::ok);
	FAT_EQ(std::string_view(name.data()) == "A.TXT", 1);
	FAT_STATUS(fileSystem.ReadDirectory(directoryHandle, entry, name), ResultStatus::ok);
	FAT_EQ(std::string_view(name.data()) == "SUB", 1);
	FAT_EQ(entry.isDirectory, 1);
	FAT_STATUS(fileSystem.ReadDirectory(directoryHandle, entry, name), ResultStatus::notFound);
	FAT_STATUS(fileSystem.CloseDirectory(directoryHandle), ResultStatus::ok);

	FAT_STATUS(fileSystem.OpenDirectory("/sub", directoryHandle), ResultStatus::ok);
	FAT_STATUS(fileSystem.ReadDirectory(directoryHandle, entry, name), ResultStatus::ok);
	FAT_EQ(std::string_view(name.data()) == "B.TXT", 1);
	FAT_STATUS(fileSystem.ReadDirectory(directoryHandle, entry, name), ResultStatus::notFound);
	FAT_STATUS(fileSystem.CloseDirectory(directoryHandle), ResultStatus::ok);

	FileStat stat;
	FAT_STATUS(fileSystem.Stat("/SUB", stat), ResultStatus::ok);
	FAT_EQ(stat.isDirectory, 1);
	FAT_STATUS(fileSystem.Stat("/a.txt", stat), ResultStatus::ok);
	FAT_EQ(stat.size, 4);

	FileHandle file;
	FAT_STATUS(fileSystem.Open("/SUB", OpenMode::read, file), ResultStatus::isDirectory);
	FAT_STATUS(fileSystem.OpenDirectory("/A.TXT", directoryHandle), ResultStatus::notDirectory);
}


void TestSeek() {
	std::vector<uint8> content = Text("0123456789");
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat12, 512, 1, 100, {{"DIGITS.TXT", "", content, false, false, false, {}}});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/digits.txt", OpenMode::read, handle), ResultStatus::ok);

	uint64 position = 0;
	FAT_STATUS(fileSystem.Seek(handle, 5, SeekOrigin::begin, position), ResultStatus::ok);
	FAT_EQ(position, 5);

	std::array<uint8, 2> part{};
	std::size_t count = 0;
	FAT_STATUS(fileSystem.Read(handle, part, count), ResultStatus::ok);
	FAT_EQ(count, 2);
	FAT_EQ(part[0], '5');

	FAT_STATUS(fileSystem.Seek(handle, 0, SeekOrigin::current, position), ResultStatus::ok);
	FAT_EQ(position, 7);

	FAT_STATUS(fileSystem.Seek(handle, -2, SeekOrigin::end, position), ResultStatus::ok);
	FAT_EQ(position, 8);

	FAT_STATUS(fileSystem.Seek(handle, 10, SeekOrigin::end, position), ResultStatus::ok);
	FAT_EQ(position, 20);
	FAT_STATUS(fileSystem.Read(handle, part, count), ResultStatus::ok);
	FAT_EQ(count, 0);

	FAT_STATUS(fileSystem.Seek(handle, -1, SeekOrigin::begin, position), ResultStatus::outOfRange);
	FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);
}


void TestRemovedMedium() {
	std::vector<uint8> content = Text("present");
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 512, 1, 5000, {{"CARD.TXT", "", content, false, false, false, {}}});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/card.txt", OpenMode::read, handle), ResultStatus::ok);

	disk.SetPresent(false);
	std::array<uint8, 8> data{};
	std::size_t count = 0;
	FileStat stat;
	FAT_STATUS(fileSystem.Read(handle, data, count), ResultStatus::notReady);
	FAT_STATUS(fileSystem.Stat("/card.txt", stat), ResultStatus::notReady);

	disk.SetPresent(true);
	FAT_STATUS(fileSystem.Unmount(), ResultStatus::ok);
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FAT_STATUS(fileSystem.Read(handle, data, count), ResultStatus::badFileNumber);
}


void TestBadFormat() {
	std::vector<uint8> zeros(512 * 64, 0);
	TestDisk disk(512, zeros);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::notRecognized);
	FAT_STATUS(fileSystem.Unmount(), ResultStatus::noInit);
}


// Rewires a FAT16 file: logical cluster k of the file holds the bytes content[k * clusterBytes ...] in physical cluster clusters[k],
// and the chain follows the list. The first physical cluster is the directory entry's first cluster, so the entry stays as built.
void RelocateFat16(std::vector<uint8>& bytes, const FatTest::Layout& layout, const std::vector<uint32>& clusters, const std::vector<uint8>& content) {
	uint32 clusterBytes = layout.ClusterBytes();
	for (std::size_t index = 0; index < clusters.size(); index++) {
		uint32 cluster = clusters[index];
		uint32 value = index + 1 == clusters.size() ? 0xFFFFU : clusters[index + 1];
		for (uint32 copy = 0; copy < layout.fatCount; copy++) {
			std::size_t base = static_cast<std::size_t>(layout.FatOffset()) + static_cast<std::size_t>(copy) * layout.fatSectors * layout.bytesPerSector;
			std::size_t offset = base + static_cast<std::size_t>(cluster) * 2;
			bytes[offset] = static_cast<uint8>(value & 0xFFU);
			bytes[offset + 1] = static_cast<uint8>(value >> 8);
		}

		std::size_t from = index * clusterBytes;
		std::size_t count = std::min<std::size_t>(clusterBytes, content.size() - from);
		std::size_t at = static_cast<std::size_t>(layout.DataSector(cluster, 0)) * layout.bytesPerSector;
		std::copy_n(content.begin() + static_cast<std::ptrdiff_t>(from), count, bytes.begin() + static_cast<std::ptrdiff_t>(at));
	}
}


// Opens path with a fresh handle, seeks to offset and reads out.size() bytes. Returns the count read.
template<typename Module>
std::size_t ReadAt(Module& fileSystem, std::string_view path, uint64 offset, std::vector<uint8>& out) {
	FileHandle handle;
	FAT_STATUS(fileSystem.Open(path, OpenMode::read, handle), ResultStatus::ok);

	uint64 position = 0;
	FAT_STATUS(fileSystem.Seek(handle, static_cast<int64>(offset), SeekOrigin::begin, position), ResultStatus::ok);
	std::size_t count = 0;
	FAT_STATUS(fileSystem.Read(handle, out, count), ResultStatus::ok);
	FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);
	return count;
}


// Every offset that starts or ends mid-sector, or at a cluster's last byte, against every length of the matrix. The file is
// content, and each read must return the file's bytes from that offset, clipped at the end of the file.
template<typename Module>
void CheckReadMatrix(Module& fileSystem, std::string_view path, const std::vector<uint8>& content, uint32 clusterBytes) {
	const uint32 offsets[5] = {0, 1, 511, 512, clusterBytes - 1};
	const std::size_t lengths[6] = {1, 511, 512, 513, 4097, 1048576};
	for (uint32 offset : offsets) {
		for (std::size_t length : lengths) {
			std::vector<uint8> out(length);
			std::size_t count = ReadAt(fileSystem, path, offset, out);
			std::size_t expected = std::min<std::size_t>(length, content.size() - offset);
			FAT_EQ(count, expected);
			FAT_EQ(std::equal(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(count), content.begin() + offset), 1);
		}
	}
}


// FAT16 with 2048-byte clusters: an eight-cluster file is one run on the medium, so a read of all of it in one call is one
// device read of the data area, and the FAT walk and the root directory are the reads before the data.
void TestContiguousFileIsOneRead() {
	std::vector<uint8> content = Pattern(8 * 2048, 3);
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 512, 4, 5000, {{"RUN.BIN", "", content, false, false, false, {}}});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/run.bin", OpenMode::read, handle), ResultStatus::ok);
	disk.ClearReadLog();
	std::vector<uint8> read(content.size());
	std::size_t count = 0;
	FAT_STATUS(fileSystem.Read(handle, read, count), ResultStatus::ok);
	FAT_EQ(count, content.size());
	FAT_EQ(std::equal(read.begin(), read.end(), content.begin()), 1);
	FAT_EQ(disk.DataReadCount(layout.firstDataSector), 1);
	FAT_EQ(disk.LargestDataRead(layout.firstDataSector), content.size());
	FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);
}


// Six 1024-byte clusters in three runs of two: (2, 3), (12, 13) and (22, 23). One device read of the data area per run.
void TestFragmentedFileIsOneReadPerFragment() {
	std::vector<uint8> content = Pattern(6 * 1024, 9);
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 512, 2, 5000, {{"FRAG.BIN", "", content, false, false, false, {}}});
	RelocateFat16(image, layout, {2, 3, 12, 13, 22, 23}, content);
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/frag.bin", OpenMode::read, handle), ResultStatus::ok);
	disk.ClearReadLog();
	std::vector<uint8> read(content.size());
	std::size_t count = 0;
	FAT_STATUS(fileSystem.Read(handle, read, count), ResultStatus::ok);
	FAT_EQ(count, content.size());
	FAT_EQ(std::equal(read.begin(), read.end(), content.begin()), 1);
	FAT_EQ(disk.DataReadCount(layout.firstDataSector), 3);
	FAT_EQ(disk.LargestDataRead(layout.firstDataSector), 2048);
	FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);
}


// A contiguous file and the same file with every cluster in its own run, 1 MB plus 5000 bytes, on a FAT16 volume with 2048-byte
// clusters. Both are read at every offset and length of the matrix, the contiguous one through the writable and the read-only build.
void TestReadMatrixOnContiguousAndFragmentedFile() {
	const std::size_t size = 1048576 + 5000;
	std::vector<uint8> content = Pattern(size, 5);
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 512, 4, 5000, {{"BIG.BIN", "", content, false, false, false, {}}});

	{
		TestDisk disk(512, image);
		Fat fileSystem;
		FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		CheckReadMatrix(fileSystem, "/big.bin", content, 2048);
	}

	{
		TestDisk disk(512, image);
		FatFileSystem<512, 4, 2, 128, 256, false> fileSystem;
		FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
		CheckReadMatrix(fileSystem, "/big.bin", content, 2048);
	}

	std::vector<uint32> clusters;
	for (uint32 index = 0; index < static_cast<uint32>((size + 2047) / 2048); index++) {
		clusters.push_back(2 + 2 * index);
	}

	RelocateFat16(image, layout, clusters, content);
	TestDisk disk(512, image);
	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	CheckReadMatrix(fileSystem, "/big.bin", content, 2048);
}


// A write into a file, a whole-sector write and a write that starts mid-sector, then a read of the whole file: the read returns
// the written bytes. The sector buffer holds no data between calls, so the read goes to the medium and sees the writes.
void TestWriteThenReadBack() {
	std::vector<uint8> content = Pattern(4 * 2048, 11);
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 512, 4, 5000, {{"WRITE.BIN", "", content, false, false, false, {}}});
	TestDisk disk(512, image);

	Fat fileSystem;
	FAT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	std::vector<uint8> first = Pattern(1024, 77);
	std::vector<uint8> second = Pattern(100, 151);
	FileHandle handle;
	FAT_STATUS(fileSystem.Open("/write.bin", OpenMode::read | OpenMode::write, handle), ResultStatus::ok);

	uint64 position = 0;
	std::size_t written = 0;
	FAT_STATUS(fileSystem.Seek(handle, 512, SeekOrigin::begin, position), ResultStatus::ok);
	FAT_STATUS(fileSystem.Write(handle, first, written), ResultStatus::ok);
	FAT_EQ(written, first.size());

	FAT_STATUS(fileSystem.Seek(handle, 3000, SeekOrigin::begin, position), ResultStatus::ok);
	FAT_STATUS(fileSystem.Write(handle, second, written), ResultStatus::ok);
	FAT_EQ(written, second.size());
	FAT_STATUS(fileSystem.Close(handle), ResultStatus::ok);

	std::copy(first.begin(), first.end(), content.begin() + 512);
	std::copy(second.begin(), second.end(), content.begin() + 3000);
	std::vector<uint8> read;
	ReadWhole(fileSystem, "/write.bin", read);
	FAT_EQ(read.size(), content.size());
	FAT_EQ(std::equal(read.begin(), read.end(), content.begin()), 1);
}
}


int main() {
	TestEveryFatType();
	TestClusterChainAcrossFatSector();
	TestLongName();
	TestLongNameChecksumMismatch();
	TestDeletedEntryIsSkipped();
	TestSector4096();
	TestBuilderImageReadOnly();
	TestDirectoryListing();
	TestSeek();
	TestRemovedMedium();
	TestBadFormat();
	TestContiguousFileIsOneRead();
	TestFragmentedFileIsOneReadPerFragment();
	TestReadMatrixOnContiguousAndFragmentedFile();
	TestWriteThenReadBack();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d FAT test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("FAT tests passed\n");
	return 0;
}
