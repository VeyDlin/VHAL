#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/FileSystem/Partition/MbrPartitionScheme.h>
#include <Utilities/FileSystem/Partition/PartitionBlockDevice.h>
#include <Utilities/FileSystem/Partition/PartitionDetector.h>
#include <Utilities/FileSystem/Partition/PartitionTable.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <initializer_list>
#include <span>
#include <vector>


// Host tests of the partition view. Each test builds its disk in memory, writes the partition table with the byte layout of the
// sources, and checks the ranges the detector returns and the block mapping of the partition device. The small endian readers of
// the test are independent of the library, so a broken byte order in the library cannot hide behind the same code here.


namespace {


int failureCount = 0;


using MbrDetector4 = PartitionDetector<4, MbrPartitionScheme>;
using MbrDetector2 = PartitionDetector<2, MbrPartitionScheme>;


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPartitionDetection.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPartitionDetection.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


#define PD_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define PD_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)


// An in-memory medium of whole blocks. The test writes the image through Block(), which gives the bytes of one block.
class Disk : public IBlockDevice {
private:
	uint32 blockSize;
	uint32 blockCount;
	std::vector<uint8> bytes;
	bool readOnly = false;


public:
	Disk(uint32 size, uint32 count) : blockSize(size), blockCount(count), bytes(static_cast<std::size_t>(size) * count, 0) {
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

		std::size_t offset = static_cast<std::size_t>(firstBlock) * blockSize;
		std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(offset), data.size(), data.begin());
		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (readOnly) {
			return ResultStatus::readOnly;
		}

		std::size_t offset = static_cast<std::size_t>(firstBlock) * blockSize;
		std::copy_n(data.begin(), data.size(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
		return ResultStatus::ok;
	}


	ResultStatus Sync() override {
		return ResultStatus::ok;
	}


	ResultStatus IsReadOnly() override {
		return readOnly ? ResultStatus::readOnly : ResultStatus::ok;
	}


	ResultStatus IsPresent() override {
		return ResultStatus::ok;
	}


	void SetReadOnly() {
		readOnly = true;
	}


	uint8* Block(uint32 index) {
		return bytes.data() + static_cast<std::size_t>(index) * blockSize;
	}
};


// One partition record of the MBR table: type, first LBA and the number of LBAs. The other fields are zero.
struct MbrEntry {
	uint8 type;
	uint32 firstBlock;
	uint32 blockCount;
};


[[maybe_unused]] void Put16(std::span<uint8> bytes, std::size_t offset, uint16 value) {
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, offset, value);
}


void Put32(std::span<uint8> bytes, std::size_t offset, uint32 value) {
	ByteOrderCodec::Put<uint32, ByteOrder::little>(bytes, offset, value);
}


[[maybe_unused]] void Put64(std::span<uint8> bytes, std::size_t offset, uint64 value) {
	ByteOrderCodec::Put<uint64, ByteOrder::little>(bytes, offset, value);
}


// Writes the legacy MBR of UEFI 2.10, 5.2.1, Table 5.1: the signature at byte 510 and the four partition records at byte 446, each
// 16 bytes with the type at 4, the first LBA at 8 and the LBA count at 12.
void WriteMbr(Disk& disk, std::initializer_list<MbrEntry> entries) {
	std::span<uint8> sector(disk.Block(0), 512);
	std::fill(sector.begin(), sector.end(), 0);

	uint32 index = 0;
	for (const MbrEntry& entry : entries) {
		std::size_t offset = 446 + 16 * index;
		sector[offset + 4] = entry.type;
		Put32(sector, offset + 8, entry.firstBlock);
		Put32(sector, offset + 12, entry.blockCount);
		index++;
	}

	sector[510] = 0x55;
	sector[511] = 0xAA;
}


// The protective MBR of UEFI 2.10, 5.2.3, Table 5.4: one record of type 0xEE at LBA 1, covering the disk.
void WriteProtectiveMbr(Disk& disk) {
	WriteMbr(disk, {{0xEE, 1, disk.GetBlockCount() - 1}});
}


std::array<uint8, 4096> Scratch() {
	return std::array<uint8, 4096>{};
}


void TestMbrOnePartition() {
	Disk disk(512, 256);
	WriteMbr(disk, {{0x0C, 8, 200}});

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 1);
	PD_EQ(table.At(0).firstBlock, 8);
	PD_EQ(table.At(0).blockCount, 200);
}


void TestMbrFourPartitions() {
	Disk disk(512, 1024);
	WriteMbr(disk, {{0x0C, 8, 100}, {0x83, 200, 300}, {0x07, 600, 200}, {0xAF, 800, 224}});

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 4);

	const uint32 firstBlocks[4] = {8, 200, 600, 800};
	const uint32 blockCounts[4] = {100, 300, 200, 224};
	for (uint32 index = 0; index < 4; index++) {
		PD_EQ(table.At(index).firstBlock, firstBlocks[index]);
		PD_EQ(table.At(index).blockCount, blockCounts[index]);
	}
}


void TestMbrIgnoresEmptyRecords() {
	Disk disk(512, 256);
	WriteMbr(disk, {{0x0C, 8, 100}, {0x00, 0, 0}, {0x83, 200, 50}, {0x00, 220, 0}});

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 2);
	PD_EQ(table.At(0).firstBlock, 8);
	PD_EQ(table.At(1).firstBlock, 200);
}


void TestMbrOverlapRefused() {
	Disk disk(512, 512);
	WriteMbr(disk, {{0x0C, 8, 100}, {0x83, 50, 100}});

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::invalidData);
}


void TestMbrPastEndRefused() {
	Disk disk(512, 100);
	WriteMbr(disk, {{0x0C, 90, 20}});

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::invalidData);
}


void TestMbrBadSignature() {
	Disk disk(512, 256);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::notRecognized);
}


void TestMbrTableTooSmall() {
	Disk disk(512, 1024);
	WriteMbr(disk, {{0x0C, 8, 100}, {0x83, 200, 100}, {0x07, 400, 100}});

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<2> table;
	PD_STATUS(MbrDetector2::Detect(disk, scratch, table), ResultStatus::filled);
}


void TestProtectiveMbrIsNotAnMbrTable() {
	Disk disk(512, 512);
	WriteProtectiveMbr(disk);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::notRecognized);
}


void TestScratchTooSmall() {
	Disk disk(512, 512);
	WriteMbr(disk, {{0x0C, 8, 100}});

	std::array<uint8, 256> scratch{};
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::invalidParameter);
}


void TestPartitionDeviceMapsBlocks() {
	Disk disk(512, 256);
	WriteMbr(disk, {{0x0C, 10, 4}});
	disk.Block(10)[0] = 0x5A;
	disk.Block(12)[7] = 0xA5;

	PartitionBlockDevice partition(disk, {10, 4});
	PD_STATUS(partition.Attach(), ResultStatus::ok);
	PD_EQ(partition.GetBlockSize(), 512);
	PD_EQ(partition.GetBlockCount(), 4);

	std::array<uint8, 512> data{};
	PD_STATUS(partition.Read(0, data), ResultStatus::ok);
	PD_EQ(data[0], 0x5A);

	PD_STATUS(partition.Read(2, data), ResultStatus::ok);
	PD_EQ(data[7], 0xA5);

	PD_STATUS(partition.Read(4, data), ResultStatus::outOfRange);

	std::array<uint8, 512> writeData{};
	writeData[3] = 0x3C;
	PD_STATUS(partition.Write(1, writeData), ResultStatus::ok);
	PD_EQ(disk.Block(11)[3], 0x3C);
	PD_STATUS(partition.Sync(), ResultStatus::ok);
}


void TestPartitionDeviceRefusesBadRange() {
	Disk disk(512, 256);

	PartitionBlockDevice pastEnd(disk, {250, 10});
	PD_STATUS(pastEnd.Attach(), ResultStatus::outOfRange);
	PD_EQ(pastEnd.GetBlockCount(), 0);

	PartitionBlockDevice empty(disk, {0, 0});
	PD_STATUS(empty.Attach(), ResultStatus::invalidParameter);

	PartitionBlockDevice unnumbered(disk, {0xFFFFFFFFu, 2});
	PD_STATUS(unnumbered.Attach(), ResultStatus::outOfRange);
}


void TestPartitionDeviceFollowsReadOnly() {
	Disk disk(512, 256);
	disk.SetReadOnly();

	PartitionBlockDevice partition(disk, {0, 16});
	PD_STATUS(partition.Attach(), ResultStatus::ok);
	PD_STATUS(partition.IsReadOnly(), ResultStatus::readOnly);

	std::array<uint8, 512> data{};
	PD_STATUS(partition.Write(0, data), ResultStatus::readOnly);
}
}


int main() {
	TestMbrOnePartition();
	TestMbrFourPartitions();
	TestMbrIgnoresEmptyRecords();
	TestMbrOverlapRefused();
	TestMbrPastEndRefused();
	TestMbrBadSignature();
	TestMbrTableTooSmall();
	TestProtectiveMbrIsNotAnMbrTable();
	TestScratchTooSmall();
	TestPartitionDeviceMapsBlocks();
	TestPartitionDeviceRefusesBadRange();
	TestPartitionDeviceFollowsReadOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d partition detection test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("partition detection tests passed\n");
	return 0;
}
