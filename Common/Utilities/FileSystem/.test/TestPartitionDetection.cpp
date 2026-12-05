#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/FileSystem/Partition/GptPartitionScheme.h>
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
using GptDetector4 = PartitionDetector<4, GptPartitionScheme>;
using FullDetector4 = PartitionDetector<4, MbrPartitionScheme, GptPartitionScheme>;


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


// CRC-32/ISO-HDLC written from its definition, so the images of the test do not depend on the library under test: polynomial
// 0x04C11DB7 in reflected form, initial value all ones, final XOR all ones. Its check value is 0xCBF43926.
uint32 ReferenceCrc32(std::span<const uint8> data) {
	uint32 crc = 0xFFFFFFFFu;
	for (uint8 value : data) {
		crc ^= value;
		for (uint32 bit = 0; bit < 8; bit++) {
			crc = (crc & 1) != 0 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
		}
	}

	return crc ^ 0xFFFFFFFFu;
}


constexpr uint32 GptEntryCount = 128;
constexpr uint32 GptEntrySize = 128;


// One GPT partition entry: the two LBA fields. The type GUID is non-zero, so the entry is in use.
struct GptPartition {
	uint64 firstBlock;
	uint64 lastBlock;
};


// The LBA layout of a GPT disk: the primary header at LBA 1, the entry array after it, the backup array before the last LBA, and
// the backup header at the last LBA. The usable range is between the two arrays (UEFI 2.10, 5.3.1).
struct GptLayout {
	uint64 firstUsable;
	uint64 lastUsable;
	uint64 primaryEntryLba;
	uint64 backupEntryLba;
	uint64 backupHeaderLba;
};


GptLayout MakeGptLayout(uint32 blockSize, uint32 blockCount) {
	uint64 entryBytes = static_cast<uint64>(GptEntryCount) * GptEntrySize;
	uint64 entryBlocks = (entryBytes + blockSize - 1) / blockSize;

	GptLayout layout;
	layout.primaryEntryLba = 2;
	layout.firstUsable = 2 + entryBlocks;
	layout.backupHeaderLba = blockCount - 1;
	layout.backupEntryLba = layout.backupHeaderLba - entryBlocks;
	layout.lastUsable = layout.backupEntryLba - 1;
	return layout;
}


// Writes the entry array of UEFI 2.10, 5.3.3, Table 5.6: the type GUID at 0, the first LBA at 32, the last LBA at 40 and the name
// at 56. The array is contiguous in the disk image, so it may span blocks.
void WriteEntryArray(Disk& disk, uint64 firstLba, std::span<const GptPartition> partitions) {
	uint8* base = disk.Block(static_cast<uint32>(firstLba));
	std::size_t arrayBytes = static_cast<std::size_t>(GptEntryCount) * GptEntrySize;
	std::fill_n(base, arrayBytes, 0);

	for (std::size_t index = 0; index < partitions.size(); index++) {
		uint8* entry = base + index * GptEntrySize;
		for (uint32 byte = 0; byte < 16; byte++) {
			entry[byte] = 0x11;
		}

		std::span<uint8> entryBytes(entry, GptEntrySize);
		Put64(entryBytes, 32, partitions[index].firstBlock);
		Put64(entryBytes, 40, partitions[index].lastBlock);
	}
}


uint32 EntryArrayCrc(Disk& disk, uint64 firstLba, bool corrupt) {
	const uint8* base = disk.Block(static_cast<uint32>(firstLba));
	std::size_t arrayBytes = static_cast<std::size_t>(GptEntryCount) * GptEntrySize;
	uint32 crc = ReferenceCrc32(std::span<const uint8>(base, arrayBytes));
	return corrupt ? crc ^ 1u : crc;
}


// Writes the GPT header of UEFI 2.10, 5.3.2, Table 5.5: the signature, the revision 1.0, the 92-byte header, the CRCs, the two
// header LBAs, the usable range, the disk GUID, the entry array location and size. A corrupt flag changes the stored header CRC
// alone, so the header is rejected while every field stays readable.
void WriteGptHeader(Disk& disk, uint64 myLba, uint64 alternateLba, const GptLayout& layout, uint64 entryLba, uint32 arrayCrc, bool corrupt) {
	std::span<uint8> block(disk.Block(static_cast<uint32>(myLba)), disk.GetBlockSize());
	std::fill(block.begin(), block.end(), 0);

	const char signature[8] = {'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T'};
	for (std::size_t index = 0; index < 8; index++) {
		block[index] = static_cast<uint8>(signature[index]);
	}

	Put32(block, 8, 0x00010000);
	Put32(block, 12, 92);
	Put64(block, 24, myLba);
	Put64(block, 32, alternateLba);
	Put64(block, 40, layout.firstUsable);
	Put64(block, 48, layout.lastUsable);
	for (std::size_t index = 56; index < 72; index++) {
		block[index] = 0x22;
	}

	Put64(block, 72, entryLba);
	Put32(block, 80, GptEntryCount);
	Put32(block, 84, GptEntrySize);
	Put32(block, 88, arrayCrc);

	uint32 headerCrc = ReferenceCrc32(block.first(92));
	if (corrupt) {
		headerCrc ^= 1u;
	}

	Put32(block, 16, headerCrc);
}


// Builds a whole GPT disk: the protective MBR, both entry arrays, and both headers. The primary and the backup may hold different
// entries, so a test can tell which one was read. A corrupt flag breaks one CRC of the primary or of the backup header.
void BuildGpt(
	Disk& disk,
	std::span<const GptPartition> primary,
	std::span<const GptPartition> backup,
	bool corruptPrimaryHeader = false,
	bool corruptPrimaryArray = false,
	bool corruptBackupHeader = false) {
	GptLayout layout = MakeGptLayout(disk.GetBlockSize(), disk.GetBlockCount());
	WriteProtectiveMbr(disk);
	WriteEntryArray(disk, layout.primaryEntryLba, primary);
	WriteEntryArray(disk, layout.backupEntryLba, backup);
	WriteGptHeader(disk, 1, layout.backupHeaderLba, layout, layout.primaryEntryLba, EntryArrayCrc(disk, layout.primaryEntryLba, corruptPrimaryArray), corruptPrimaryHeader);
	WriteGptHeader(disk, layout.backupHeaderLba, 1, layout, layout.backupEntryLba, EntryArrayCrc(disk, layout.backupEntryLba, false), corruptBackupHeader);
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


void TestBlockTooSmall() {
	Disk disk(256, 64);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::notSupported);
	PD_STATUS(GptDetector4::Detect(disk, scratch, table), ResultStatus::notSupported);
}


void TestGptEntryLargerThanBlock() {
	Disk disk(512, 512);
	GptPartition parts[1] = {{100, 199}};
	BuildGpt(disk, parts, parts);

	std::span<uint8> header(disk.Block(1), 512);
	Put32(header, 84, 1024);
	Put32(header, 16, 0);
	Put32(header, 16, ReferenceCrc32(header.first(92)));

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(GptDetector4::Detect(disk, scratch, table), ResultStatus::notSupported);
}


void TestReferenceCrc32() {
	const uint8 check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
	PD_EQ(ReferenceCrc32(check), 0xCBF43926u);
}


void TestGptPrimary() {
	Disk disk(512, 512);
	GptPartition parts[2] = {{100, 199}, {300, 399}};
	BuildGpt(disk, parts, parts);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 2);
	PD_EQ(table.At(0).firstBlock, 100);
	PD_EQ(table.At(0).blockCount, 100);
	PD_EQ(table.At(1).firstBlock, 300);
	PD_EQ(table.At(1).blockCount, 100);
}


void TestGptSchemeAlone() {
	Disk disk(512, 512);
	GptPartition parts[1] = {{100, 199}};
	BuildGpt(disk, parts, parts);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(GptDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 1);
	PD_EQ(table.At(0).firstBlock, 100);
	PD_EQ(table.At(0).blockCount, 100);
}


void TestGptBadHeaderCrcFallsBack() {
	Disk disk(512, 512);
	GptPartition primary[1] = {{100, 199}};
	GptPartition backup[1] = {{300, 399}};
	BuildGpt(disk, primary, backup, true, false, false);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 1);
	PD_EQ(table.At(0).firstBlock, 300);
	PD_EQ(table.At(0).blockCount, 100);
}


void TestGptBadArrayCrcFallsBack() {
	Disk disk(512, 512);
	GptPartition primary[1] = {{100, 199}};
	GptPartition backup[1] = {{300, 399}};
	BuildGpt(disk, primary, backup, false, true, false);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 1);
	PD_EQ(table.At(0).firstBlock, 300);
	PD_EQ(table.At(0).blockCount, 100);
}


void TestGptBothTablesInvalid() {
	Disk disk(512, 512);
	GptPartition primary[1] = {{100, 199}};
	GptPartition backup[1] = {{300, 399}};
	BuildGpt(disk, primary, backup, true, false, true);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::invalidData);
}


void TestGptNeedsProtectiveMbr() {
	Disk disk(512, 512);
	GptPartition parts[1] = {{100, 199}};
	BuildGpt(disk, parts, parts);
	std::fill_n(disk.Block(0), 512, 0);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(GptDetector4::Detect(disk, scratch, table), ResultStatus::notRecognized);
}


void TestGptOverlapRefused() {
	Disk disk(512, 512);
	GptPartition parts[2] = {{100, 200}, {150, 250}};
	BuildGpt(disk, parts, parts);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::invalidData);
}


void TestGptPastDiskRefused() {
	Disk disk(512, 512);
	GptPartition parts[1] = {{100, 600}};
	BuildGpt(disk, parts, parts);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::invalidData);
}


void TestGptPastLastUsableRefused() {
	Disk disk(512, 512);
	GptPartition parts[1] = {{100, 500}};
	BuildGpt(disk, parts, parts);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::invalidData);
}


void TestSector4096Mbr() {
	Disk disk(4096, 64);
	WriteMbr(disk, {{0x0C, 16, 32}});

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(MbrDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 1);
	PD_EQ(table.At(0).firstBlock, 16);
	PD_EQ(table.At(0).blockCount, 32);
}


void TestSector4096Gpt() {
	Disk disk(4096, 64);
	GptPartition parts[1] = {{10, 20}};
	BuildGpt(disk, parts, parts);

	std::array<uint8, 4096> scratch = Scratch();
	PartitionTable<4> table;
	PD_STATUS(FullDetector4::Detect(disk, scratch, table), ResultStatus::ok);
	PD_EQ(table.Count(), 1);
	PD_EQ(table.At(0).firstBlock, 10);
	PD_EQ(table.At(0).blockCount, 11);
}


void TestPartitionTableRefusals() {
	PartitionTable<2> table;
	PD_STATUS(table.Add({0, 0}), ResultStatus::invalidParameter);
	PD_STATUS(table.Add({0xFFFFFFFFu, 2}), ResultStatus::outOfRange);
	PD_STATUS(table.Add({8, 4}), ResultStatus::ok);
	PD_STATUS(table.Add({11, 4}), ResultStatus::invalidData);
	PD_STATUS(table.Add({20, 4}), ResultStatus::ok);
	PD_STATUS(table.Add({30, 4}), ResultStatus::filled);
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

	std::array<uint8, 512> data{};
	PD_STATUS(pastEnd.Read(0, data), ResultStatus::noInit);
	PD_STATUS(pastEnd.Write(0, data), ResultStatus::noInit);
	PD_STATUS(pastEnd.Sync(), ResultStatus::noInit);
	PD_STATUS(pastEnd.IsReadOnly(), ResultStatus::noInit);
	PD_STATUS(pastEnd.IsPresent(), ResultStatus::noInit);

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
	TestBlockTooSmall();
	TestReferenceCrc32();
	TestGptPrimary();
	TestGptSchemeAlone();
	TestGptBadHeaderCrcFallsBack();
	TestGptBadArrayCrcFallsBack();
	TestGptBothTablesInvalid();
	TestGptNeedsProtectiveMbr();
	TestGptOverlapRefused();
	TestGptPastDiskRefused();
	TestGptPastLastUsableRefused();
	TestGptEntryLargerThanBlock();
	TestSector4096Mbr();
	TestSector4096Gpt();
	TestPartitionTableRefusals();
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
