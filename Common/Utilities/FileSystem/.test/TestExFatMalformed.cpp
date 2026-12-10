#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include "ExFatImage.h"
#include "FatTestDisk.h"
#include <array>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>


// Host tests of malformed exFAT volumes: each case corrupts one structure of a volume built by ExFatImage.h, and the module must
// refuse the volume, skip the damaged set, or report the damage when a read reaches it, with the status the exFAT specification
// calls for. A file set is checked for what its own bytes show; a FAT chain is checked where a read or a seek walks it, so Open
// of a file with a damaged chain succeeds and the error comes with the read that reaches the damage.


namespace {


using Module = ExFatFileSystem<512, 4, 2, 128, 256>;


int failureCount = 0;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatMalformed.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestExFatMalformed.cpp:%d: %s is false\n", line, expression);
	}
}


void ExpectBytes(const std::vector<uint8>& actual, const std::vector<uint8>& expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatMalformed.cpp:%d: %s holds %zu bytes that differ from the %zu expected\n", line, expression, actual.size(), expected.size());
	}
}


#define EX_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define EX_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)
#define EX_BYTES(actual, expected) ExpectBytes(actual, expected, #actual, __LINE__)


void PutLittle(std::vector<uint8>& target, std::size_t at, uint64 value, uint32 size) {
	for (uint32 part = 0; part < size; part++) {
		target[at + part] = static_cast<uint8>(value >> (8 * part));
	}
}


// Recomputes the boot checksum (section 3.4) after a change to the main boot region, so that a field can be changed alone.
void ResignBootRegion(std::vector<uint8>& bytes, uint32 sectorBytes) {
	uint32 checksum = 0;
	for (std::size_t index = 0; index < static_cast<std::size_t>(sectorBytes) * 11; index++) {
		if (index == 106 || index == 107 || index == 112) {
			continue;
		}

		checksum = ((checksum & 1) != 0 ? 0x80000000U : 0U) + (checksum >> 1) + bytes[index];
	}

	for (std::size_t offset = static_cast<std::size_t>(sectorBytes) * 11; offset < static_cast<std::size_t>(sectorBytes) * 12; offset += 4) {
		PutLittle(bytes, offset, checksum, 4);
	}
}


// The volume: README.TXT, and FRAG.BIN, 3000 bytes of six clusters, scattered so that each cluster is followed by a free one.
ExFatTest::Image BuildImage() {
	ExFatTest::Image image(9, 0, 600);
	std::vector<ExFatTest::EntrySpec> entries;

	ExFatTest::EntrySpec readme;
	readme.name = "README.TXT";
	readme.data = std::vector<uint8>{'h', 'i'};
	entries.push_back(readme);

	ExFatTest::EntrySpec fragmented;
	fragmented.name = "FRAG.BIN";
	fragmented.data = std::vector<uint8>(3000, 0x5A);
	fragmented.scattered = true;
	entries.push_back(fragmented);

	image.Build(entries);
	return image;
}


// The byte offset of a cluster's FAT entry in the image.
std::size_t FatEntryOffset(const ExFatTest::Image& image, uint32 cluster) {
	return static_cast<std::size_t>(image.GetLayout().fatOffsetBytes) + static_cast<std::size_t>(cluster) * 4;
}


// Reads the whole of an open file in 256-byte chunks. The status is the first one that is not ok, or ok at the end of the file.
ResultStatus ReadToEnd(Module& fileSystem, FileHandle& handle, std::vector<uint8>& data) {
	data.clear();
	std::array<uint8, 256> chunk{};
	while (true) {
		std::size_t count = 0;
		ResultStatus status = fileSystem.Read(handle, chunk, count);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (count == 0) {
			return ResultStatus::ok;
		}

		data.insert(data.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(count));
	}
}


void TestBootChecksumMismatch() {
	ExFatTest::Image image = BuildImage();
	std::vector<uint8> bytes = image.Bytes();
	bytes[100] = static_cast<uint8>(bytes[100] ^ 0x01);
	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::invalidData);
}


void TestBadBootSignature() {
	ExFatTest::Image image = BuildImage();
	std::vector<uint8> bytes = image.Bytes();
	bytes[510] = 0x00;
	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::notRecognized);
}


// Two FATs are TexFAT (section 1.5), which this module does not read, so it refuses the volume with notSupported.
void TestTwoFatsRefused() {
	ExFatTest::Image image = BuildImage();
	std::vector<uint8> bytes = image.Bytes();
	bytes[110] = 2;
	ResignBootRegion(bytes, 512);
	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::notSupported);
}


// A free cluster (0) in the chain, where the next cluster is read: the read that reaches it is invalidData (section 4.1).
void TestFreeClusterInChain() {
	ExFatTest::Image image = BuildImage();
	const std::vector<uint32> chain = image.ChainOf(image.Placements()[1].firstCluster);
	EX_TRUE(chain.size() >= 2);
	std::vector<uint8> bytes = image.Bytes();
	PutLittle(bytes, FatEntryOffset(image, chain[0]), 0, 4);

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FileHandle handle;
	EX_STATUS(fileSystem.Open("/FRAG.BIN", OpenMode::read, handle), ResultStatus::ok);
	std::vector<uint8> data;
	EX_STATUS(ReadToEnd(fileSystem, handle, data), ResultStatus::invalidData);
	fileSystem.Close(handle);
}


// A bad cluster (0xFFFFFFF7, section 4.1) in the chain: the read that reaches it is invalidData.
void TestBadClusterInChain() {
	ExFatTest::Image image = BuildImage();
	const std::vector<uint32> chain = image.ChainOf(image.Placements()[1].firstCluster);
	EX_TRUE(chain.size() >= 2);
	std::vector<uint8> bytes = image.Bytes();
	PutLittle(bytes, FatEntryOffset(image, chain[0]), 0xFFFFFFF7U, 4);

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FileHandle handle;
	EX_STATUS(fileSystem.Open("/FRAG.BIN", OpenMode::read, handle), ResultStatus::ok);
	std::vector<uint8> data;
	EX_STATUS(ReadToEnd(fileSystem, handle, data), ResultStatus::invalidData);
	fileSystem.Close(handle);
}


// The end-of-chain marker where a cluster follows: the file is shorter in the FAT than its data length, so the read is invalidData.
void TestChainEndsEarly() {
	ExFatTest::Image image = BuildImage();
	const std::vector<uint32> chain = image.ChainOf(image.Placements()[1].firstCluster);
	EX_TRUE(chain.size() >= 2);
	std::vector<uint8> bytes = image.Bytes();
	PutLittle(bytes, FatEntryOffset(image, chain[0]), 0xFFFFFFFFU, 4);

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FileHandle handle;
	EX_STATUS(fileSystem.Open("/FRAG.BIN", OpenMode::read, handle), ResultStatus::ok);
	std::vector<uint8> data;
	EX_STATUS(ReadToEnd(fileSystem, handle, data), ResultStatus::invalidData);
	fileSystem.Close(handle);
}


// A chain that runs past the data length is not walked past it: the last cluster of the data is pointed back at the first, and
// the file still reads its six clusters of data correctly, with no error.
void TestChainRunsPastLengthNotWalked() {
	ExFatTest::Image image = BuildImage();
	const std::vector<uint32> chain = image.ChainOf(image.Placements()[1].firstCluster);
	EX_TRUE(chain.size() == 6);
	std::vector<uint8> bytes = image.Bytes();
	PutLittle(bytes, FatEntryOffset(image, chain.back()), chain.front(), 4);

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FileHandle handle;
	EX_STATUS(fileSystem.Open("/FRAG.BIN", OpenMode::read, handle), ResultStatus::ok);
	std::vector<uint8> data;
	EX_STATUS(ReadToEnd(fileSystem, handle, data), ResultStatus::ok);
	EX_BYTES(data, std::vector<uint8>(3000, 0x5A));
	fileSystem.Close(handle);
}


// A file set whose checksum does not match (section 6.3.3) is skipped: the rest of the directory stays readable.
void TestSetChecksumMismatchSkipsSet() {
	ExFatTest::Image image = BuildImage();
	const uint64 rootOffset = image.GetLayout().ClusterOffset(image.GetLayout().rootFirstCluster);
	std::vector<uint8> bytes = image.Bytes();
	// The root holds the bitmap, the up-case table and the label (three entries), then the first set, README.TXT, at 96 bytes.
	bytes[static_cast<std::size_t>(rootOffset) + 96 + 4] ^= 0x01;

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FileStat stat;
	EX_STATUS(fileSystem.Stat("/README.TXT", stat), ResultStatus::noSuchFileOrDirectory);
	EX_STATUS(fileSystem.Stat("/FRAG.BIN", stat), ResultStatus::ok);
}


// An unknown critical entry in the root (section 8.2) makes the volume invalid; the label entry at 64 bytes is changed.
void TestCriticalUnknownEntry() {
	ExFatTest::Image image = BuildImage();
	const uint64 rootOffset = image.GetLayout().ClusterOffset(image.GetLayout().rootFirstCluster);
	std::vector<uint8> bytes = image.Bytes();
	bytes[static_cast<std::size_t>(rootOffset) + 64] = 0x86;

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::invalidData);
}


// An unknown benign entry (section 8.2) is ignored: the listing is the same as for a volume without it.
void TestBenignUnknownEntryIgnored() {
	ExFatTest::Image image = BuildImage();
	const uint64 rootOffset = image.GetLayout().ClusterOffset(image.GetLayout().rootFirstCluster);
	std::vector<uint8> bytes = image.Bytes();
	bytes[static_cast<std::size_t>(rootOffset) + 64] = 0xE0;

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::ok);
	FileStat stat;
	EX_STATUS(fileSystem.Stat("/README.TXT", stat), ResultStatus::ok);
	EX_STATUS(fileSystem.Stat("/FRAG.BIN", stat), ResultStatus::ok);
}


// The up-case table checksum (section 7.2.2) is checked at mount: a changed mapping is refused.
void TestUpCaseChecksumMismatch() {
	ExFatTest::Image image = BuildImage();
	const uint64 tableOffset = image.GetLayout().ClusterOffset(image.GetLayout().upCaseFirstCluster);
	std::vector<uint8> bytes = image.Bytes();
	bytes[static_cast<std::size_t>(tableOffset) + 'a' * 2] = 0x42;

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::invalidData);
}


// A root whose FAT chain loops back on itself never ends: the mount refuses the volume. The root here is one cluster, so the
// loop is the cluster's own entry pointing at itself.
void TestRootChainCycle() {
	ExFatTest::Image image = BuildImage();
	const uint32 root = image.GetLayout().rootFirstCluster;
	std::vector<uint8> bytes = image.Bytes();
	PutLittle(bytes, FatEntryOffset(image, root), root, 4);

	Module fileSystem;
	FatTest::Disk disk(512, bytes);
	EX_STATUS(fileSystem.Mount(disk), ResultStatus::invalidData);
}
}


int main() {
	TestBootChecksumMismatch();
	TestBadBootSignature();
	TestTwoFatsRefused();
	TestFreeClusterInChain();
	TestBadClusterInChain();
	TestChainEndsEarly();
	TestChainRunsPastLengthNotWalked();
	TestSetChecksumMismatchSkipsSet();
	TestCriticalUnknownEntry();
	TestBenignUnknownEntryIgnored();
	TestUpCaseChecksumMismatch();
	TestRootChainCycle();

	if (failureCount != 0) {
		std::printf("exFAT malformed-volume tests failed: %d\n", failureCount);
		return 1;
	}

	std::printf("exFAT malformed-volume tests passed\n");
	return 0;
}
