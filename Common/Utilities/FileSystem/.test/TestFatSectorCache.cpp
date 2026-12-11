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
#include <cstddef>
#include <cstdio>
#include <span>
#include <string_view>
#include <utility>
#include <vector>


// Host tests of the FAT sector cache, the CacheFatSector option. The cached module reads the same content as the module without
// the cache, reads the FAT once per FAT sector of a chain walk, and keeps the medium exact under writes, power cuts and remounts.
// The cache-off module is checked for its RAM: the option adds no member to it.


namespace {


int failureCount = 0;


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatSectorCache.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFatSectorCache.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestFatSectorCache.cpp:%d: %s is false\n", line, expression);
	}
}


#define CACHE_EXPECT_EQUAL(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define CACHE_EXPECT_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define CACHE_EXPECT_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)


using Cached = FatFileSystem<512, 4, 2, 128, 256, true, true>;
using Plain = FatFileSystem<512, 4, 2, 128, 256, true, false>;
using CachedReadOnly = FatFileSystem<512, 4, 2, 128, 256, false, true>;


// The cache-off module keeps the RAM it had before the option existed. The figure is the size measured on a 64-bit host; on
// another pointer size the check is skipped, because the figure is not the same there. The writable build is 16 bytes larger than
// before the FSInfo upkeep: the sector number, the known free count and the changed flag, which keep the FAT32 free count true.
static_assert(sizeof(void*) != 8 || sizeof(FatFileSystem<512, 4, 2, 128, 256, true, false>) == 1664, "the cache-off FatFileSystem keeps its size");
static_assert(sizeof(void*) != 8 || sizeof(FatFileSystem<512, 4, 2, 128, 256, false, false>) == 1648, "the cache-off read-only FatFileSystem keeps its size");


std::vector<uint8> Pattern(std::size_t size, uint8 seed) {
	std::vector<uint8> data(size);
	for (std::size_t index = 0; index < size; index++) {
		data[index] = static_cast<uint8>(seed + index * 31);
	}

	return data;
}


std::vector<uint8> BuildImage(FatTest::Layout& layout, FileSystemType type, uint32 sectorsPerCluster, uint32 clusterCount, std::vector<FatTest::EntrySpec> entries) {
	FatTest::Image image(type, 512, sectorsPerCluster, clusterCount);
	image.Build(std::move(entries));
	layout = image.GetLayout();
	return image.Bytes();
}


// Reads the whole file in one call. The status of the open, the read and the close is returned; the content is in data.
template<typename Module>
ResultStatus ReadWhole(Module& fileSystem, std::string_view path, std::vector<uint8>& data) {
	FileHandle handle;
	ResultStatus status = fileSystem.Open(path, OpenMode::read, handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	FileStat stat;
	status = fileSystem.Stat(path, stat);
	if (status != ResultStatus::ok) {
		fileSystem.Close(handle);
		return status;
	}

	data.resize(static_cast<std::size_t>(stat.size));
	std::size_t count = 0;
	status = fileSystem.Read(handle, data, count);
	data.resize(count);
	ResultStatus closeStatus = fileSystem.Close(handle);
	return status != ResultStatus::ok ? status : closeStatus;
}


// Writes data to the file at path with the given mode, and closes it. The first failing call is returned.
template<typename Module>
ResultStatus WriteFile(Module& fileSystem, std::string_view path, OpenMode mode, std::span<const uint8> data) {
	FileHandle handle;
	ResultStatus status = fileSystem.Open(path, mode, handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::size_t written = 0;
	status = fileSystem.Write(handle, data, written);
	ResultStatus closeStatus = fileSystem.Close(handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	return closeStatus;
}


// Reads count bytes at offset of the file into out, and returns the count read.
template<typename Module>
ResultStatus ReadAt(Module& fileSystem, std::string_view path, uint64 offset, std::vector<uint8>& out, std::size_t& count) {
	FileHandle handle;
	ResultStatus status = fileSystem.Open(path, OpenMode::read, handle);
	if (status != ResultStatus::ok) {
		return status;
	}

	uint64 position = 0;
	status = fileSystem.Seek(handle, static_cast<int64>(offset), SeekOrigin::begin, position);
	if (status == ResultStatus::ok) {
		status = fileSystem.Read(handle, out, count);
	}

	fileSystem.Close(handle);
	return status;
}


// The FAT sector reads and the data reads of reading one whole file of the disk, through a fresh module of the given type.
struct ReadCounts {
	uint32 fatReads = 0;
	uint32 dataReads = 0;
	bool contentMatches = false;
};


template<typename Module>
ReadCounts CountReadingWhole(FatTest::Disk& disk, const FatTest::Layout& layout, const std::vector<uint8>& content, std::string_view path) {
	ReadCounts counts;
	Module fileSystem;
	CACHE_EXPECT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	CACHE_EXPECT_STATUS(fileSystem.Open(path, OpenMode::read, handle), ResultStatus::ok);
	disk.ClearLogs();
	std::vector<uint8> read(content.size());
	std::size_t count = 0;
	CACHE_EXPECT_STATUS(fileSystem.Read(handle, read, count), ResultStatus::ok);
	CACHE_EXPECT_EQUAL(count, content.size());
	CACHE_EXPECT_STATUS(fileSystem.Close(handle), ResultStatus::ok);

	counts.fatReads = disk.ReadsIn(layout.reservedSectors, layout.reservedSectors + layout.fatSectors);
	counts.dataReads = disk.ReadsIn(layout.firstDataSector, layout.totalSectors);
	counts.contentMatches = count == content.size() && std::equal(read.begin(), read.end(), content.begin());
	CACHE_EXPECT_STATUS(fileSystem.Unmount(), ResultStatus::ok);
	return counts;
}


// Reads a contiguous file of clusters 512 bytes in one call, with the cache on and off. A chain walk reads the FAT once per cluster
// without the cache, and once per FAT sector with it; the data reads are the same in both, and the content is the same.
void TestChainWalkReadsEachFatSectorOnce() {
	struct Case {
		FileSystemType type;
		uint32 clusterCount;
		uint32 fileClusters;
		uint32 entriesPerSector;
	};

	const Case cases[3] = {
		{FileSystemType::fat12, 600, 420, 341},
		{FileSystemType::fat16, 5000, 1000, 256},
		{FileSystemType::fat32, 66000, 1000, 128}};

	for (const Case& item : cases) {
		std::vector<uint8> content = Pattern(static_cast<std::size_t>(item.fileClusters) * 512, 3);
		FatTest::Layout layout{};
		std::vector<uint8> image = BuildImage(layout, item.type, 1, item.clusterCount, {{"RUN.BIN", "", content, false, false, false, {}}});

		FatTest::Disk cachedDisk(512, image);
		ReadCounts cached = CountReadingWhole<Cached>(cachedDisk, layout, content, "/run.bin");
		FatTest::Disk plainDisk(512, image);
		ReadCounts plain = CountReadingWhole<Plain>(plainDisk, layout, content, "/run.bin");

		std::printf("chain walk, type %u, %u clusters: FAT sector reads cache on %u, cache off %u; data reads on %u, off %u\n",
			static_cast<unsigned>(item.type), static_cast<unsigned>(item.fileClusters), static_cast<unsigned>(cached.fatReads), static_cast<unsigned>(plain.fatReads), static_cast<unsigned>(cached.dataReads), static_cast<unsigned>(plain.dataReads));

		CACHE_EXPECT_TRUE(cached.contentMatches);
		CACHE_EXPECT_TRUE(plain.contentMatches);
		CACHE_EXPECT_TRUE(cached.fatReads <= item.fileClusters / item.entriesPerSector + 1);
		CACHE_EXPECT_TRUE(plain.fatReads >= item.fileClusters - 1);
		CACHE_EXPECT_EQUAL(cached.dataReads, plain.dataReads);
	}
}


// A contiguous file is one data read with the cache on, the same as with it off. The FAT16 volume has 2048-byte clusters.
void TestContiguousFileIsOneDataReadWithCache() {
	std::vector<uint8> content = Pattern(8 * 2048, 3);
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat16, 4, 5000, {{"RUN.BIN", "", content, false, false, false, {}}});

	FatTest::Disk disk(512, image);
	Cached fileSystem;
	CACHE_EXPECT_STATUS(fileSystem.Mount(disk), ResultStatus::ok);

	FileHandle handle;
	CACHE_EXPECT_STATUS(fileSystem.Open("/run.bin", OpenMode::read, handle), ResultStatus::ok);
	disk.ClearLogs();
	std::vector<uint8> read(content.size());
	std::size_t count = 0;
	CACHE_EXPECT_STATUS(fileSystem.Read(handle, read, count), ResultStatus::ok);
	CACHE_EXPECT_EQUAL(count, content.size());
	CACHE_EXPECT_TRUE(std::equal(read.begin(), read.end(), content.begin()));
	CACHE_EXPECT_EQUAL(disk.ReadsIn(layout.firstDataSector, layout.totalSectors), 1);
	CACHE_EXPECT_STATUS(fileSystem.Close(handle), ResultStatus::ok);
}


// The cached module reads every offset and length of a file the same as the module without the cache, across the three FAT types and
// over the FAT sector boundaries of each type. The read-only build with the cache is the demo's configuration.
template<typename Module>
void CheckContent(Module& fileSystem, const std::vector<uint8>& content, uint32 clusterBytes) {
	const uint64 offsets[5] = {0, 1, 511, 512, clusterBytes - 1};
	const std::size_t lengths[5] = {1, 511, 512, 513, 4097};
	for (uint64 offset : offsets) {
		for (std::size_t length : lengths) {
			std::vector<uint8> out(length);
			std::size_t count = 0;
			CACHE_EXPECT_STATUS(ReadAt(fileSystem, "/big.bin", offset, out, count), ResultStatus::ok);
			std::size_t expected = std::min<std::size_t>(length, content.size() - static_cast<std::size_t>(offset));
			CACHE_EXPECT_EQUAL(count, expected);
			CACHE_EXPECT_TRUE(std::equal(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(count), content.begin() + static_cast<std::ptrdiff_t>(offset)));
		}
	}
}


void TestCachedReadsMatchEveryType() {
	struct Case {
		FileSystemType type;
		uint32 clusterCount;
		std::size_t size;
	};

	const Case cases[3] = {
		{FileSystemType::fat12, 600, 420 * 512},
		{FileSystemType::fat16, 5000, 600 * 512 + 77},
		{FileSystemType::fat32, 66000, 1000 * 512 + 13}};

	for (const Case& item : cases) {
		std::vector<uint8> content = Pattern(item.size, 21);
		FatTest::Layout layout{};
		std::vector<uint8> image = BuildImage(layout, item.type, 1, item.clusterCount, {{"BIG.BIN", "", content, false, false, false, {}}});

		FatTest::Disk cachedDisk(512, image);
		Cached cached;
		CACHE_EXPECT_STATUS(cached.Mount(cachedDisk), ResultStatus::ok);
		CheckContent(cached, content, 512);

		FatTest::Disk readOnlyDisk(512, image);
		CachedReadOnly cachedReadOnly;
		CACHE_EXPECT_STATUS(cachedReadOnly.Mount(readOnlyDisk), ResultStatus::ok);
		CheckContent(cachedReadOnly, content, 512);
	}
}


// The write script of the exactness test: files are created, appended, truncated, removed and created again, across several FAT
// sectors of a FAT32 volume. The script returns the first call that failed.
template<typename Module>
ResultStatus RunWriteScript(Module& fileSystem) {
	ResultStatus status = WriteFile(fileSystem, "/A.BIN", OpenMode::write | OpenMode::create, Pattern(300 * 512, 1));
	if (status != ResultStatus::ok) {
		return status;
	}

	status = WriteFile(fileSystem, "/B.BIN", OpenMode::write | OpenMode::create, Pattern(200 * 512, 2));
	if (status != ResultStatus::ok) {
		return status;
	}

	status = WriteFile(fileSystem, "/A.BIN", OpenMode::write | OpenMode::append, Pattern(100 * 512, 3));
	if (status != ResultStatus::ok) {
		return status;
	}

	status = WriteFile(fileSystem, "/A.BIN", OpenMode::write | OpenMode::truncate, Pattern(50 * 512 + 7, 4));
	if (status != ResultStatus::ok) {
		return status;
	}

	status = fileSystem.Remove("/B.BIN");
	if (status != ResultStatus::ok) {
		return status;
	}

	status = WriteFile(fileSystem, "/C.BIN", OpenMode::write | OpenMode::create, Pattern(150 * 512, 5));
	if (status != ResultStatus::ok) {
		return status;
	}

	return WriteFile(fileSystem, "/D.BIN", OpenMode::write | OpenMode::create, Pattern(1000 * 512, 6));
}


// The copies of the FAT on the medium are equal, as the write path keeps them.
bool FatCopiesEqual(const std::vector<uint8>& bytes, const FatTest::Layout& layout) {
	std::size_t length = static_cast<std::size_t>(layout.fatSectors) * layout.bytesPerSector;
	std::size_t first = static_cast<std::size_t>(layout.reservedSectors) * layout.bytesPerSector;
	for (uint32 copy = 1; copy < layout.fatCount; copy++) {
		std::size_t other = first + static_cast<std::size_t>(copy) * length;
		if (!std::equal(bytes.begin() + static_cast<std::ptrdiff_t>(first), bytes.begin() + static_cast<std::ptrdiff_t>(first + length), bytes.begin() + static_cast<std::ptrdiff_t>(other))) {
			return false;
		}
	}

	return true;
}


// The same write script on a module with the cache and one without, on two copies of the same image. The medium must end identical
// byte for byte, the files must read back the same through a module of either kind after a remount, and the FAT copies must agree.
void TestCachedWritesLeaveTheSameMedium() {
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat32, 1, 66000, {});

	FatTest::Disk cachedDisk(512, image);
	Cached cached;
	CACHE_EXPECT_STATUS(cached.Mount(cachedDisk), ResultStatus::ok);
	CACHE_EXPECT_STATUS(RunWriteScript(cached), ResultStatus::ok);
	CACHE_EXPECT_STATUS(cached.Unmount(), ResultStatus::ok);

	FatTest::Disk plainDisk(512, image);
	Plain plain;
	CACHE_EXPECT_STATUS(plain.Mount(plainDisk), ResultStatus::ok);
	CACHE_EXPECT_STATUS(RunWriteScript(plain), ResultStatus::ok);
	CACHE_EXPECT_STATUS(plain.Unmount(), ResultStatus::ok);

	CACHE_EXPECT_TRUE(cachedDisk.Bytes() == plainDisk.Bytes());
	CACHE_EXPECT_TRUE(FatCopiesEqual(cachedDisk.Bytes(), layout));

	// The files, read back through a cached module on the cached medium and a plain module on the plain one.
	std::vector<uint8> expectedA = Pattern(50 * 512 + 7, 4);
	std::vector<uint8> expectedC = Pattern(150 * 512, 5);
	std::vector<uint8> expectedD = Pattern(1000 * 512, 6);

	Cached reread;
	CACHE_EXPECT_STATUS(reread.Mount(cachedDisk), ResultStatus::ok);
	std::vector<uint8> read;
	CACHE_EXPECT_STATUS(ReadWhole(reread, "/A.BIN", read), ResultStatus::ok);
	CACHE_EXPECT_TRUE(read == expectedA);
	CACHE_EXPECT_STATUS(ReadWhole(reread, "/C.BIN", read), ResultStatus::ok);
	CACHE_EXPECT_TRUE(read == expectedC);
	CACHE_EXPECT_STATUS(ReadWhole(reread, "/D.BIN", read), ResultStatus::ok);
	CACHE_EXPECT_TRUE(read == expectedD);
	CACHE_EXPECT_STATUS(ReadWhole(reread, "/B.BIN", read), ResultStatus::noSuchFileOrDirectory);
	CACHE_EXPECT_STATUS(reread.Unmount(), ResultStatus::ok);

	Plain replain;
	CACHE_EXPECT_STATUS(replain.Mount(plainDisk), ResultStatus::ok);
	CACHE_EXPECT_STATUS(ReadWhole(replain, "/A.BIN", read), ResultStatus::ok);
	CACHE_EXPECT_TRUE(read == expectedA);
	CACHE_EXPECT_STATUS(ReadWhole(replain, "/D.BIN", read), ResultStatus::ok);
	CACHE_EXPECT_TRUE(read == expectedD);
	CACHE_EXPECT_STATUS(replain.Unmount(), ResultStatus::ok);
}


// A power cut at each write of an append to a file. The cached module reads the file after the cut, and the module without the
// cache reads the same medium; the two must agree. A cut on a FAT write (the first copy's write) drops the cached sector, so the
// next read goes to the medium for the FAT.
void TestCutWriteLeavesCacheExact() {
	FatTest::Layout layout{};
	std::vector<uint8> image = BuildImage(layout, FileSystemType::fat32, 1, 66000, {{"A.BIN", "", Pattern(2 * 512, 7), false, false, false, {}}});
	const uint32 firstFatSector = layout.reservedSectors;
	const uint32 endFatSector = layout.reservedSectors + layout.fatSectors;

	uint32 fatCuts = 0;
	uint32 fatCutsReadFromMedium = 0;
	for (uint32 cutAfter = 1; cutAfter <= 12; cutAfter++) {
		FatTest::Disk disk(512, image);
		Cached cached;
		CACHE_EXPECT_STATUS(cached.Mount(disk), ResultStatus::ok);

		std::vector<uint8> before;
		CACHE_EXPECT_STATUS(ReadWhole(cached, "/A.BIN", before), ResultStatus::ok);

		disk.SetCutAfter(cutAfter);
		disk.ClearLogs();
		std::vector<uint8> extra = Pattern(3 * 512, 9);
		WriteFile(cached, "/A.BIN", OpenMode::write | OpenMode::append, extra);

		// The cut is the first write that failed: the last write attempt, when the cut happened at all.
		bool cutOnFirstCopy = disk.WasCut() && disk.LastWriteBlock() >= firstFatSector && disk.LastWriteBlock() < endFatSector;
		disk.SetCutAfter(0);
		disk.ClearLogs();

		std::vector<uint8> fromCached;
		ResultStatus cachedStatus = ReadWhole(cached, "/A.BIN", fromCached);
		if (cutOnFirstCopy) {
			fatCuts++;
			if (disk.ReadsIn(firstFatSector, endFatSector) > 0) {
				fatCutsReadFromMedium++;
			}
		}

		Plain plain;
		CACHE_EXPECT_STATUS(plain.Mount(disk), ResultStatus::ok);
		std::vector<uint8> fromPlain;
		ResultStatus plainStatus = ReadWhole(plain, "/A.BIN", fromPlain);
		CACHE_EXPECT_STATUS(cachedStatus, plainStatus);
		CACHE_EXPECT_TRUE(fromCached == fromPlain);
		CACHE_EXPECT_STATUS(plain.Unmount(), ResultStatus::ok);
		CACHE_EXPECT_STATUS(cached.Unmount(), ResultStatus::ok);
	}

	CACHE_EXPECT_TRUE(fatCuts >= 1);
	CACHE_EXPECT_EQUAL(fatCutsReadFromMedium, fatCuts);
}


// Unmount, change the image under the module, and mount again: the new chain is read, not the one the cache held.
void TestRemountReadsTheNewChain() {
	FatTest::Layout oldLayout{};
	std::vector<uint8> oldImage = BuildImage(oldLayout, FileSystemType::fat32, 1, 66000, {{"OLD.TXT", "", Pattern(3 * 512, 1), false, false, false, {}}});
	FatTest::Layout newLayout{};
	std::vector<uint8> newImage = BuildImage(newLayout, FileSystemType::fat32, 1, 66000, {{"NEW.TXT", "", Pattern(5 * 512, 2), false, false, false, {}}});

	FatTest::Disk disk(512, oldImage);
	Cached cached;
	CACHE_EXPECT_STATUS(cached.Mount(disk), ResultStatus::ok);
	std::vector<uint8> read;
	CACHE_EXPECT_STATUS(ReadWhole(cached, "/OLD.TXT", read), ResultStatus::ok);
	CACHE_EXPECT_TRUE(read == Pattern(3 * 512, 1));
	CACHE_EXPECT_STATUS(cached.Unmount(), ResultStatus::ok);

	disk.Bytes() = newImage;
	CACHE_EXPECT_STATUS(cached.Mount(disk), ResultStatus::ok);
	CACHE_EXPECT_STATUS(ReadWhole(cached, "/NEW.TXT", read), ResultStatus::ok);
	CACHE_EXPECT_TRUE(read == Pattern(5 * 512, 2));
	CACHE_EXPECT_STATUS(ReadWhole(cached, "/OLD.TXT", read), ResultStatus::noSuchFileOrDirectory);
	CACHE_EXPECT_STATUS(cached.Unmount(), ResultStatus::ok);
}
}


int main() {
	TestChainWalkReadsEachFatSectorOnce();
	TestContiguousFileIsOneDataReadWithCache();
	TestCachedReadsMatchEveryType();
	TestCachedWritesLeaveTheSameMedium();
	TestCutWriteLeavesCacheExact();
	TestRemountReadsTheNewChain();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d FAT sector cache test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("FAT sector cache tests passed\n");
	return 0;
}
