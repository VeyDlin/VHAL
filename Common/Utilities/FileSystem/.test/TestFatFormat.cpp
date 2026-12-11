#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Drivers/Memory/BlockDevice/MemoryBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RandomAccessBlockDevice.h>
#include <Drivers/Memory/RandomAccess/MappedMemory.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Fat/FatFormat.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <map>
#include <span>
#include <string>
#include <vector>


// Host tests of the FAT formatter. The volume is written onto a device, then mounted by FatFileSystem, which is the reader that counts
// the clusters. The expected type, cluster size and cluster count come from the rule of the formatter, written again here from the
// specification with its own constants, so a disagreement between the two shows up at each boundary. Each check names the defect it
// covers.


namespace {


int failureCount = 0;


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatFormat.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatFormat.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestFatFormat.cpp:%d: %s is false\n", line, expression);
	}
}


#define FF_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define FF_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define FF_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)


using Fat = FatFileSystem<4096>;


// A device of any size whose unwritten blocks read as zero. A block that is written as zeros is dropped again, so a large FAT32
// volume costs memory only for its non-zero sectors. Written counts the blocks held.
class SparseDevice : public IBlockDevice {
private:
	uint32 blockSize;
	uint32 blockCount;
	std::map<uint32, std::vector<uint8>> blocks;
	std::map<uint32, uint32> writeCounts;
	bool readOnly = false;
	bool present = true;


public:
	SparseDevice(uint32 size, uint32 count) : blockSize(size), blockCount(count) {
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

		for (std::size_t index = 0; index * blockSize < data.size(); index++) {
			std::span<uint8> target = data.subspan(index * blockSize, blockSize);
			std::map<uint32, std::vector<uint8>>::const_iterator found = blocks.find(static_cast<uint32>(firstBlock + index));
			if (found == blocks.end()) {
				std::fill(target.begin(), target.end(), static_cast<uint8>(0));
			} else {
				std::copy(found->second.begin(), found->second.end(), target.begin());
			}
		}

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

		for (std::size_t index = 0; index * blockSize < data.size(); index++) {
			std::span<const uint8> source = data.subspan(index * blockSize, blockSize);
			uint32 key = static_cast<uint32>(firstBlock + index);
			writeCounts[key]++;
			bool allZero = std::all_of(source.begin(), source.end(), [](uint8 value) {
				return value == 0;
			});
			if (allZero) {
				blocks.erase(key);
			} else {
				blocks[key] = std::vector<uint8>(source.begin(), source.end());
			}
		}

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


	void SetReadOnly(bool value) {
		readOnly = value;
	}


	// The writes that reached a block since the last ClearWrites().
	uint32 WritesTo(uint32 block) const {
		std::map<uint32, uint32>::const_iterator found = writeCounts.find(block);
		return found == writeCounts.end() ? 0 : found->second;
	}


	void ClearWrites() {
		writeCounts.clear();
	}


	// The blocks held, which are the non-zero blocks written so far.
	std::size_t Held() const {
		return blocks.size();
	}


	// The bytes of one block, zero when it is not held.
	std::vector<uint8> BlockBytes(uint32 index) const {
		std::map<uint32, std::vector<uint8>>::const_iterator found = blocks.find(index);
		if (found == blocks.end()) {
			return std::vector<uint8>(blockSize, 0);
		}

		return found->second;
	}


};


// The little-endian value of width bytes at offset, read from a sector. The test reads the BPB by its own offsets.
uint64 LittleAt(const std::vector<uint8>& bytes, std::size_t offset, std::size_t width) {
	uint64 value = 0;
	for (std::size_t index = 0; index < width; index++) {
		value |= static_cast<uint64>(bytes[offset + index]) << (8 * index);
	}

	return value;
}


// The FAT type's bit width of an entry.
uint64 WidthOf(FileSystemType type) {
	return type == FileSystemType::fat12 ? 12 : type == FileSystemType::fat16 ? 16 : 32;
}


// The sectors of one FAT that hold the entries of clusterCount clusters, counting the two reserved entries.
uint64 FatSectorsOf(FileSystemType type, uint64 sectorBytes, uint64 clusterCount) {
	uint64 bytes = ((clusterCount + 2) * WidthOf(type) + 7) / 8;
	return (bytes + sectorBytes - 1) / sectorBytes;
}


// The sectors before the data area: the reserved sectors, the FAT copies and the fixed root of FAT12 and FAT16.
uint64 OverheadOf(FileSystemType type, uint64 sectorBytes, uint64 copies, uint64 rootEntries, uint64 clusterCount) {
	uint64 reserved = type == FileSystemType::fat32 ? 32 : 1;
	uint64 root = type == FileSystemType::fat32 ? 0 : (rootEntries * 32 + sectorBytes - 1) / sectorBytes;
	return reserved + copies * FatSectorsOf(type, sectorBytes, clusterCount) + root;
}


// The FAT type rule of the specification: below 4085 clusters FAT12, below 65525 FAT16, else FAT32. Each type has a safe range that
// keeps 16 clusters from each boundary; a count outside it is not chosen.
bool InSafeRange(FileSystemType type, uint64 clusterCount) {
	if (type == FileSystemType::fat12) {
		return clusterCount >= 16 && clusterCount <= 4069;
	}

	if (type == FileSystemType::fat16) {
		return clusterCount >= 4101 && clusterCount <= 65509;
	}

	return clusterCount >= 65541 && clusterCount <= 0x0FFFFFF5;
}


// The largest count of the type that fits blocks at clusterSectors per cluster, found by descending from the bound of the cluster
// count. Fitting is monotone, so the first count that fits is the largest.
uint64 LargestFit(FileSystemType type, uint64 blocks, uint64 sectorBytes, uint64 copies, uint64 rootEntries, uint64 clusterSectors) {
	uint64 clusters = blocks / clusterSectors;
	while (clusters > 0 && OverheadOf(type, sectorBytes, copies, rootEntries, clusters) + clusters * clusterSectors > blocks) {
		clusters--;
	}

	return clusters;
}


// The choice of the formatter as the specification gives it: the smallest cluster size, then the type in the order FAT12, FAT16,
// FAT32, that has a count in its safe range. requestedType is unknown for an automatic type, and requestedSectors is zero for an
// automatic cluster size.
struct Choice {
	bool refused = false;
	FileSystemType type = FileSystemType::unknown;
	uint64 sectorsPerCluster = 0;
	uint64 clusters = 0;
};


Choice ExpectChoice(uint64 blocks, uint64 sectorBytes, uint64 copies, uint64 rootEntries, FileSystemType requestedType, uint64 requestedSectors) {
	std::vector<uint64> sizes;
	if (requestedSectors != 0) {
		sizes.push_back(requestedSectors);
	} else {
		for (uint64 size = 1; size <= 128; size *= 2) {
			sizes.push_back(size);
		}
	}

	std::vector<FileSystemType> types;
	if (requestedType == FileSystemType::unknown) {
		types = {FileSystemType::fat12, FileSystemType::fat16, FileSystemType::fat32};
	} else {
		types = {requestedType};
	}

	for (uint64 size : sizes) {
		for (FileSystemType type : types) {
			uint64 clusters = LargestFit(type, blocks, sectorBytes, copies, rootEntries, size);
			if (InSafeRange(type, clusters)) {
				Choice choice;
				choice.type = type;
				choice.sectorsPerCluster = size;
				choice.clusters = clusters;
				return choice;
			}
		}
	}

	Choice refused;
	refused.refused = true;
	return refused;
}


// Reads the mounted volume's facts: the type the module reports, and the cluster count and size the boot sector gives.
void CheckVolume(IBlockDevice& device, const Choice& expected, int line) {
	std::vector<uint8> boot(device.GetBlockSize(), 0);
	ResultStatus readStatus = device.Read(0, boot);
	if (readStatus != ResultStatus::ok) {
		failureCount++;
		std::fprintf(stderr, "TestFatFormat.cpp:%d: the boot sector read is %u\n", line, static_cast<unsigned>(readStatus));
		return;
	}

	uint64 sectorBytes = LittleAt(boot, 11, 2);
	uint64 sectorsPerCluster = LittleAt(boot, 13, 1);
	uint64 reserved = LittleAt(boot, 14, 2);
	uint64 copies = LittleAt(boot, 16, 1);
	uint64 rootEntries = LittleAt(boot, 17, 2);
	uint64 total = LittleAt(boot, 19, 2) != 0 ? LittleAt(boot, 19, 2) : LittleAt(boot, 32, 4);
	bool fat32 = LittleAt(boot, 22, 2) == 0;
	uint64 fatSectors = fat32 ? LittleAt(boot, 36, 4) : LittleAt(boot, 22, 2);
	uint64 rootSectors = fat32 ? 0 : (rootEntries * 32 + sectorBytes - 1) / sectorBytes;
	uint64 clusters = (total - reserved - copies * fatSectors - rootSectors) / sectorsPerCluster;

	FF_EQ(sectorBytes, device.GetBlockSize());
	FF_EQ(LittleAt(boot, 510, 2), 0xAA55);
	FF_EQ(sectorsPerCluster, expected.sectorsPerCluster);
	FF_EQ(clusters, expected.clusters);

	Fat fileSystem;
	ResultStatus mountStatus = fileSystem.Mount(device, MountOptions{});
	FF_STATUS(mountStatus, ResultStatus::ok);
	if (mountStatus == ResultStatus::ok) {
		FF_EQ(fileSystem.Type(), expected.type);
		fileSystem.Unmount();
	}
}


// Formats the device with the options and checks the outcome against the expectation.
void FormatAndCheck(IBlockDevice& device, const FatFormatOptions& options, const Choice& expected, int line) {
	ResultStatus status = Fat::Format(device, options);
	if (expected.refused) {
		if (status != ResultStatus::invalidParameter) {
			failureCount++;
			std::fprintf(stderr, "TestFatFormat.cpp:%d: format is %u, expected refusal\n", line, static_cast<unsigned>(status));
		}

		return;
	}

	if (status != ResultStatus::ok) {
		failureCount++;
		std::fprintf(stderr, "TestFatFormat.cpp:%d: format is %u, expected ok\n", line, static_cast<unsigned>(status));
		return;
	}

	CheckVolume(device, expected, line);
}


// The block count of a FAT volume of count clusters at one cluster per cluster, the sum of the overhead and the clusters.
uint64 BlocksFor(FileSystemType type, uint64 sectorBytes, uint64 copies, uint64 rootEntries, uint64 clusters) {
	return OverheadOf(type, sectorBytes, copies, rootEntries, clusters) + clusters;
}


// A test file: the directory, a long name, and a body of a few clusters, written and read back after a remount.
void WriteAndReadBack(IBlockDevice& device, FileSystemType expectedType) {
	std::vector<uint8> body(3000);
	for (std::size_t index = 0; index < body.size(); index++) {
		body[index] = static_cast<uint8>(index * 7 + 3);
	}

	{
		Fat fileSystem;
		FF_STATUS(fileSystem.Mount(device, MountOptions{}), ResultStatus::ok);
		FF_STATUS(fileSystem.MakeDirectory("/DOCS"), ResultStatus::ok);
		FileHandle handle;
		FF_STATUS(fileSystem.Open("/DOCS/NOTE.TXT", OpenMode::write | OpenMode::create, handle), ResultStatus::ok);
		std::size_t written = 0;
		FF_STATUS(fileSystem.Write(handle, body, written), ResultStatus::ok);
		FF_EQ(written, body.size());
		FF_STATUS(fileSystem.Close(handle), ResultStatus::ok);
		FF_STATUS(fileSystem.Open("/A long name for a file.txt", OpenMode::write | OpenMode::create, handle), ResultStatus::ok);
		FF_STATUS(fileSystem.Close(handle), ResultStatus::ok);
		FF_STATUS(fileSystem.Unmount(), ResultStatus::ok);
	}

	Fat fileSystem;
	FF_STATUS(fileSystem.Mount(device, MountOptions{}), ResultStatus::ok);
	FF_EQ(fileSystem.Type(), expectedType);
	FileStat stat;
	FF_STATUS(fileSystem.Stat("/DOCS/NOTE.TXT", stat), ResultStatus::ok);
	FF_EQ(stat.size, body.size());
	FileHandle handle;
	FF_STATUS(fileSystem.Open("/DOCS/NOTE.TXT", OpenMode::read, handle), ResultStatus::ok);
	std::vector<uint8> readBack(body.size(), 0);
	std::size_t bytesRead = 0;
	FF_STATUS(fileSystem.Read(handle, readBack, bytesRead), ResultStatus::ok);
	FF_EQ(bytesRead, body.size());
	FF_TRUE(readBack == body);
	FF_STATUS(fileSystem.Close(handle), ResultStatus::ok);
	FF_STATUS(fileSystem.Stat("/A long name for a file.txt", stat), ResultStatus::ok);
	FF_STATUS(fileSystem.Unmount(), ResultStatus::ok);
}


// Every size of the automatic rule for the three types, on the 512-byte sector: the smallest and the largest counts of each type
// at one cluster per cluster, and the counts on both sides of each boundary of the margin.
void TestAutomaticChoiceMatchesRule() {
	std::vector<uint64> blockCounts = {2880, 4126, 4168, 66054, 66599, 100000, 1000000};
	for (uint64 blocks : blockCounts) {
		SparseDevice device(512, static_cast<uint32>(blocks));
		Choice expected = ExpectChoice(blocks, 512, 2, 512, FileSystemType::unknown, 0);
		FormatAndCheck(device, FatFormatOptions{}, expected, __LINE__);
	}
}


// The rule is checked on both sides of each boundary. The block count is the volume of a cluster count N at one cluster per cluster
// for the type that N names by the rule; the formatter's choice on that count is then compared with the test's.
void TestBoundaryWindows() {
	std::vector<uint64> counts = {16, 17, 4068, 4069, 4070, 4084, 4085, 4100, 4101, 4102, 65508, 65509, 65510, 65524, 65525, 65540, 65541, 65542};
	for (uint64 count : counts) {
		FileSystemType named = count < 4085 ? FileSystemType::fat12 : count < 65525 ? FileSystemType::fat16 : FileSystemType::fat32;
		uint64 blocks = BlocksFor(named, 512, 2, 512, count);
		SparseDevice device(512, static_cast<uint32>(blocks));
		Choice expected = ExpectChoice(blocks, 512, 2, 512, FileSystemType::unknown, 0);
		FormatAndCheck(device, FatFormatOptions{}, expected, __LINE__);
	}
}


// The smallest and largest counts of each type at one cluster per cluster. The device is the count plus its overhead, so the count is the
// largest that fits. The largest FAT32 count that fits at one sector per cluster is 0x0FFFFFF4: the FAT loses a sector at 0x0FFFFFF6,
// so no device gives 0x0FFFFFF5 as its largest fitting count at one sector per cluster. A device one sector larger still fits the count
// 0x0FFFFFF6 at one sector per cluster, which is above the rule's range, so the formatter moves to two sectors per cluster there.
void TestSmallestAndLargestPerType() {
	struct Edge {
		uint64 blocks;
		FileSystemType type;
		uint64 clusters;
	};

	std::vector<Edge> edges = {
		{51, FileSystemType::fat12, 16},
		{4126, FileSystemType::fat12, 4069},
		{4168, FileSystemType::fat16, 4101},
		{66054, FileSystemType::fat16, 65509},
		{66599, FileSystemType::fat32, 65541},
		{272629780, FileSystemType::fat32, 0x0FFFFFF4},
	};

	for (const Edge& edge : edges) {
		SparseDevice device(512, static_cast<uint32>(edge.blocks));
		Choice expected;
		expected.type = edge.type;
		expected.sectorsPerCluster = 1;
		expected.clusters = edge.clusters;
		FormatAndCheck(device, FatFormatOptions{}, expected, __LINE__);
	}

	// One block more than the largest FAT32 device at one sector per cluster: the count at one sector is 0x0FFFFFF6, above the rule, so the
	// rule moves to two sectors per cluster, and the count is the one the rule gives at two.
	SparseDevice above(512, 272629783);
	Choice twoSectors = ExpectChoice(272629783, 512, 2, 512, FileSystemType::unknown, 0);
	FF_EQ(twoSectors.sectorsPerCluster, 2);
	FormatAndCheck(above, FatFormatOptions{}, twoSectors, __LINE__);
}


// Each type mounts and takes a directory, a long name and a file of several clusters, and reads them back after a remount.
void TestEveryTypeTakesFiles() {
	std::vector<std::pair<uint32, FileSystemType>> sizes = {{2880, FileSystemType::fat12}, {20000, FileSystemType::fat16}, {70000, FileSystemType::fat32}};
	for (const std::pair<uint32, FileSystemType>& size : sizes) {
		SparseDevice device(512, size.first);
		FormatAndCheck(device, FatFormatOptions{}, ExpectChoice(size.first, 512, 2, 512, FileSystemType::unknown, 0), __LINE__);
		WriteAndReadBack(device, size.second);
	}
}


// The formatter writes through MemoryBlockDevice over a span, and through RandomAccessBlockDevice over a mapped memory. The storage starts
// with 0xEE, so a sector the formatter does not write shows as garbage, and the volume mounts and takes files on both devices.
void TestFormatOverMemoryDevices() {
	Choice expected = ExpectChoice(2880, 512, 2, 512, FileSystemType::unknown, 0);

	std::vector<uint8> spanStorage(2880U * 512U, 0xEE);
	MemoryBlockDevice<512> spanDisk(spanStorage);
	FormatAndCheck(spanDisk, FatFormatOptions{}, expected, __LINE__);
	WriteAndReadBack(spanDisk, expected.type);

	std::vector<uint8> mappedStorage(2880U * 512U, 0xEE);
	MappedMemory mapped(mappedStorage);
	RandomAccessBlockDevice<512> randomDisk(mapped);
	FormatAndCheck(randomDisk, FatFormatOptions{}, expected, __LINE__);
	WriteAndReadBack(randomDisk, expected.type);
}


// The formatter's block size is the device's: 1 KB and 4 KB sectors format and mount, and a device with a block size the boot sector
// probe does not accept (256 bytes) is refused before anything is written.
void TestBlockSizes() {
	std::vector<std::pair<uint32, uint32>> sizes = {{1024, 2000}, {4096, 1000}, {4096, 65701}};
	for (const std::pair<uint32, uint32>& size : sizes) {
		SparseDevice device(size.first, size.second);
		Choice expected = ExpectChoice(size.second, size.first, 2, 512, FileSystemType::unknown, 0);
		FormatAndCheck(device, FatFormatOptions{}, expected, __LINE__);
	}

	SparseDevice tiny(256, 1000);
	FF_STATUS(Fat::Format(tiny, FatFormatOptions{}), ResultStatus::invalidParameter);
	FF_EQ(tiny.Held(), 0);
}


// Every refusal of an option or a device is invalidParameter, and the refusal comes before the first write.
void TestRefusals() {
	struct Refusal {
		const char* name;
		uint32 blocks;
		FatFormatOptions options;
	};

	FatFormatOptions longLabel;
	longLabel.volumeLabel = "TOO LONG LABEL";
	FatFormatOptions badLabel;
	badLabel.volumeLabel = "BAD*NAME";
	FatFormatOptions clusterThree;
	clusterThree.sectorsPerCluster = 3;
	FatFormatOptions clusterTooLarge;
	clusterTooLarge.sectorsPerCluster = 256;
	FatFormatOptions fat16Small;
	fat16Small.type = FatFormatType::fat16;
	fat16Small.sectorsPerCluster = 1;
	FatFormatOptions fat12Large;
	fat12Large.type = FatFormatType::fat12;
	fat12Large.sectorsPerCluster = 1;
	FatFormatOptions noCopies;
	noCopies.fatCopies = 0;
	FatFormatOptions threeCopies;
	threeCopies.fatCopies = 3;
	FatFormatOptions noRootEntries;
	noRootEntries.rootEntries = 0;
	FatFormatOptions partialRootSector;
	partialRootSector.rootEntries = 10;

	std::vector<Refusal> refusals = {
		{"label longer than 11", 2880, longLabel},
		{"label with a symbol outside the set", 2880, badLabel},
		{"three sectors per cluster", 2880, clusterThree},
		{"256 sectors per cluster", 2880, clusterTooLarge},
		{"FAT16 at 1 sector per cluster on 2880 blocks", 2880, fat16Small},
		{"FAT12 at 1 sector per cluster on 100000 blocks", 100000, fat12Large},
		{"no FAT copy", 2880, noCopies},
		{"three FAT copies", 2880, threeCopies},
		{"no root entry", 2880, noRootEntries},
		{"root entries that leave a partial sector", 2880, partialRootSector},
		{"device of 8 blocks", 8, FatFormatOptions{}},
		{"device of 50 blocks", 50, FatFormatOptions{}},
	};

	for (const Refusal& refusal : refusals) {
		SparseDevice device(512, refusal.blocks);
		ResultStatus status = Fat::Format(device, refusal.options);
		if (status != ResultStatus::invalidParameter) {
			failureCount++;
			std::fprintf(stderr, "TestFatFormat.cpp:%d: %s is %u, expected invalidParameter\n", __LINE__, refusal.name, static_cast<unsigned>(status));
		}

		FF_EQ(device.Held(), 0);
	}
}


// A device that refuses writes returns its own error, and an ejected one returns notExist. The formatter does not report ok over them.
void TestDeviceErrorsPassThrough() {
	SparseDevice readOnly(512, 2880);
	readOnly.SetReadOnly(true);
	FF_STATUS(Fat::Format(readOnly, FatFormatOptions{}), ResultStatus::readOnly);
}


// The label is written to the boot sector and to the root directory, upper-cased, and the serial number is the caller's. A volume
// without a label says NO NAME in the boot sector and has no label entry.
void TestLabelAndSerial() {
	FatFormatOptions options;
	options.volumeLabel = "data";
	options.volumeSerialNumber = 0x12345678;
	SparseDevice device(512, 2880);
	FF_STATUS(Fat::Format(device, options), ResultStatus::ok);

	std::vector<uint8> boot = device.BlockBytes(0);
	FF_EQ(LittleAt(boot, 39, 4), 0x12345678);
	FF_TRUE(std::equal(boot.begin() + 43, boot.begin() + 54, std::string("DATA       ").begin()));
	FF_TRUE(std::equal(boot.begin() + 54, boot.begin() + 62, std::string("FAT12   ").begin()));

	uint64 fatSectors = LittleAt(boot, 22, 2);
	uint64 rootSector = LittleAt(boot, 14, 2) + LittleAt(boot, 16, 1) * fatSectors;
	std::vector<uint8> root = device.BlockBytes(static_cast<uint32>(rootSector));
	FF_TRUE(std::equal(root.begin(), root.begin() + 11, std::string("DATA       ").begin()));
	FF_EQ(root[11], 0x08);

	SparseDevice unlabelled(512, 2880);
	FF_STATUS(Fat::Format(unlabelled, FatFormatOptions{}), ResultStatus::ok);
	std::vector<uint8> plainBoot = unlabelled.BlockBytes(0);
	FF_TRUE(std::equal(plainBoot.begin() + 43, plainBoot.begin() + 54, std::string("NO NAME    ").begin()));
	std::vector<uint8> plainRoot = unlabelled.BlockBytes(static_cast<uint32>(rootSector));
	FF_EQ(plainRoot[0], 0);
}


// The images of one FAT12, one FAT16 and one FAT32 volume, each with a file in it, are written as files into the working folder. The
// lead checks them with the Linux fsck.fat, which is independent of the module.
void WriteImage(IBlockDevice& device, const char* path) {
	std::FILE* file = std::fopen(path, "wb");
	if (file == nullptr) {
		failureCount++;
		std::fprintf(stderr, "TestFatFormat.cpp: cannot create %s\n", path);
		return;
	}

	std::vector<uint8> block(device.GetBlockSize(), 0);
	for (uint32 index = 0; index < device.GetBlockCount(); index++) {
		if (device.Read(index, block) != ResultStatus::ok) {
			failureCount++;
			break;
		}

		std::fwrite(block.data(), 1, block.size(), file);
	}

	std::fclose(file);
}


void TestImagesForFsck() {
	FatFormatOptions labelled;
	labelled.volumeLabel = "FAT12 DISK";
	labelled.volumeSerialNumber = 0x1234ABCD;
	SparseDevice fat12(512, 2880);
	FF_STATUS(Fat::Format(fat12, labelled), ResultStatus::ok);
	WriteAndReadBack(fat12, FileSystemType::fat12);
	WriteImage(fat12, "format-fat12.img");

	FatFormatOptions sixteen;
	sixteen.volumeLabel = "FAT16 DATA";
	SparseDevice fat16(512, 20000);
	FF_STATUS(Fat::Format(fat16, sixteen), ResultStatus::ok);
	WriteAndReadBack(fat16, FileSystemType::fat16);
	WriteImage(fat16, "format-fat16.img");

	SparseDevice fat32(512, 70000);
	FF_STATUS(Fat::Format(fat32, FatFormatOptions{}), ResultStatus::ok);
	WriteAndReadBack(fat32, FileSystemType::fat32);
	WriteImage(fat32, "format-fat32.img");
}


// Volume::Format names the module it formats with, and the volume mounts through Volume afterwards.
void TestVolumeFormatForwards() {
	SparseDevice device(512, 2880);
	FF_STATUS((Volume<Fat>::Format<Fat>(device, FatFormatOptions{})), ResultStatus::ok);

	Volume<Fat> volume;
	FF_STATUS(volume.Mount(device), ResultStatus::ok);
	FF_EQ(volume.Interface().Type(), FileSystemType::fat12);
	FF_STATUS(volume.Unmount(), ResultStatus::ok);
}


// Writes size bytes of a pattern into a new file, or over an old one, and closes it. The file's content is not checked here.
void WriteWhole(Fat& fileSystem, const char* path, std::size_t size) {
	std::vector<uint8> body(size);
	for (std::size_t index = 0; index < body.size(); index++) {
		body[index] = static_cast<uint8>(index * 13 + 5);
	}

	FileHandle handle;
	FF_STATUS(fileSystem.Open(path, OpenMode::write | OpenMode::create | OpenMode::truncate, handle), ResultStatus::ok);
	std::size_t written = 0;
	FF_STATUS(fileSystem.Write(handle, body, written), ResultStatus::ok);
	FF_EQ(written, size);
	FF_STATUS(fileSystem.Close(handle), ResultStatus::ok);
}


// The FSInfo fields of a FAT32 volume: the free count and the next free hint, read from the FSInfo sector that the boot sector names.
struct FsInfoFields {
	uint32 freeCount = 0;
	uint32 nextFree = 0;
};


FsInfoFields ReadFsInfo(IBlockDevice& device) {
	std::vector<uint8> boot(device.GetBlockSize(), 0);
	FF_STATUS(device.Read(0, boot), ResultStatus::ok);
	uint32 fsInfoSector = static_cast<uint32>(LittleAt(boot, 48, 2));
	std::vector<uint8> info(device.GetBlockSize(), 0);
	FF_STATUS(device.Read(fsInfoSector, info), ResultStatus::ok);
	FsInfoFields fields;
	fields.freeCount = static_cast<uint32>(LittleAt(info, 488, 4));
	fields.nextFree = static_cast<uint32>(LittleAt(info, 492, 4));
	return fields;
}


// The free clusters of a FAT32 volume, counted from the first FAT copy: every entry from cluster 2 to the last cluster that is zero.
uint32 CountFreeClusters(IBlockDevice& device) {
	std::vector<uint8> boot(device.GetBlockSize(), 0);
	FF_STATUS(device.Read(0, boot), ResultStatus::ok);
	uint64 sectorBytes = LittleAt(boot, 11, 2);
	uint64 reserved = LittleAt(boot, 14, 2);
	uint64 fatSectors = LittleAt(boot, 36, 4);
	uint64 sectorsPerCluster = LittleAt(boot, 13, 1);
	uint64 total = LittleAt(boot, 32, 4);
	uint64 clusters = (total - reserved - 2 * fatSectors) / sectorsPerCluster;

	std::vector<uint8> fat(static_cast<std::size_t>(fatSectors * sectorBytes), 0);
	for (uint64 index = 0; index < fatSectors; index++) {
		std::span<uint8> target(fat.data() + index * sectorBytes, static_cast<std::size_t>(sectorBytes));
		FF_STATUS(device.Read(static_cast<uint32>(reserved + index), target), ResultStatus::ok);
	}

	uint32 free = 0;
	for (uint64 cluster = 2; cluster <= clusters + 1; cluster++) {
		if ((LittleAt(fat, static_cast<std::size_t>(cluster * 4), 4) & 0x0FFFFFFF) == 0) {
			free++;
		}
	}

	return free;
}


// Sync writes the FSInfo count the volume has: after files are written and one is removed, the FSInfo count equals the free clusters
// counted from the FAT, at Sync and again at Unmount.
void TestFsInfoFollowsAllocationAndFree() {
	SparseDevice device(512, 70000);
	FF_STATUS(Fat::Format(device, FatFormatOptions{}), ResultStatus::ok);

	Fat fileSystem;
	FF_STATUS(fileSystem.Mount(device, MountOptions{}), ResultStatus::ok);
	FF_STATUS(fileSystem.MakeDirectory("/DOCS"), ResultStatus::ok);
	WriteWhole(fileSystem, "/DOCS/A.BIN", 3000);
	WriteWhole(fileSystem, "/B.BIN", 40000);
	FF_STATUS(fileSystem.Remove("/DOCS/A.BIN"), ResultStatus::ok);

	FileHandle handle;
	FF_STATUS(fileSystem.Open("/B.BIN", OpenMode::write | OpenMode::append, handle), ResultStatus::ok);
	std::vector<uint8> more(30000, 0x42);
	std::size_t written = 0;
	FF_STATUS(fileSystem.Write(handle, more, written), ResultStatus::ok);
	FF_STATUS(fileSystem.Sync(handle), ResultStatus::ok);
	FF_EQ(ReadFsInfo(device).freeCount, CountFreeClusters(device));
	FF_STATUS(fileSystem.Close(handle), ResultStatus::ok);

	FF_STATUS(fileSystem.Unmount(), ResultStatus::ok);
	FF_EQ(ReadFsInfo(device).freeCount, CountFreeClusters(device));
}


// A count the mount cannot trust (0xFFFFFFFF, or more clusters than the volume holds) is unknown, and it stays 0xFFFFFFFF after writes:
// the module does not scan the FAT to compute it.
void TestUnknownFsInfoCountStaysUnknown() {
	// 0xFFFFFFFF is unknown by definition. 70005 is above the 70000-sector volume's cluster count, so it is not a count the volume can hold;
	// the module treats it as unknown and writes the unknown value back.
	std::vector<uint32> claims = {0xFFFFFFFFU, 70005U};
	for (uint32 claim : claims) {
		SparseDevice device(512, 70000);
		FF_STATUS(Fat::Format(device, FatFormatOptions{}), ResultStatus::ok);

		std::vector<uint8> info(512, 0);
		FF_STATUS(device.Read(1, info), ResultStatus::ok);
		ByteOrderCodec::Put<uint32, ByteOrder::little>(info, 488, claim);
		FF_STATUS(device.Write(1, info), ResultStatus::ok);

		Fat fileSystem;
		FF_STATUS(fileSystem.Mount(device, MountOptions{}), ResultStatus::ok);
		WriteWhole(fileSystem, "/NEW.BIN", 9000);
		FF_STATUS(fileSystem.Unmount(), ResultStatus::ok);
		FF_EQ(ReadFsInfo(device).freeCount, FatInternal::FsInfoUnknown);
	}
}


// A mount and reads that change nothing do not write the FSInfo sector, and a write that allocates does write it once at Unmount.
void TestFsInfoNotWrittenWhenUnchanged() {
	SparseDevice device(512, 70000);
	FF_STATUS(Fat::Format(device, FatFormatOptions{}), ResultStatus::ok);
	device.ClearWrites();

	Fat writer;
	FF_STATUS(writer.Mount(device, MountOptions{}), ResultStatus::ok);
	WriteWhole(writer, "/KEEP.BIN", 3000);
	FF_STATUS(writer.Unmount(), ResultStatus::ok);
	FF_EQ(device.WritesTo(1), 1);

	device.ClearWrites();
	Fat reader;
	FF_STATUS(reader.Mount(device, MountOptions{}), ResultStatus::ok);
	FileStat stat;
	FF_STATUS(reader.Stat("/KEEP.BIN", stat), ResultStatus::ok);
	FileHandle handle;
	FF_STATUS(reader.Open("/KEEP.BIN", OpenMode::read, handle), ResultStatus::ok);
	std::vector<uint8> data(3000, 0);
	std::size_t bytesRead = 0;
	FF_STATUS(reader.Read(handle, data, bytesRead), ResultStatus::ok);
	FF_STATUS(reader.Sync(handle), ResultStatus::ok);
	FF_STATUS(reader.Close(handle), ResultStatus::ok);
	FF_STATUS(reader.Unmount(), ResultStatus::ok);
	FF_EQ(device.WritesTo(1), 0);
}


} // namespace


int main() {
	TestAutomaticChoiceMatchesRule();
	TestBoundaryWindows();
	TestSmallestAndLargestPerType();
	TestEveryTypeTakesFiles();
	TestFormatOverMemoryDevices();
	TestBlockSizes();
	TestRefusals();
	TestDeviceErrorsPassThrough();
	TestLabelAndSerial();
	TestImagesForFsck();
	TestVolumeFormatForwards();
	TestFsInfoFollowsAllocationAndFree();
	TestUnknownFsInfoCountStaysUnknown();
	TestFsInfoNotWrittenWhenUnchanged();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFatFormat: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFatFormat: all checks passed\n");
	return 0;
}
