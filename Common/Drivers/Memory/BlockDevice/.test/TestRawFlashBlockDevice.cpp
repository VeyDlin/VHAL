#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include "SimSpiNor.h"
#include <cstdio>
#include <vector>


// Host tests of the block adapter over the SPI NOR driver and its chip model. The erase, program and read counts are the model's
// own counts, so each test states how many erases, programs and reads the write path may issue. A geometry fake covers the refusals
// that the chip cannot produce.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRawFlashBlockDevice.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RB_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// A raw part with a chosen geometry. Its operations do nothing: only Attach reads its geometry.
struct GeometryFake : public IRawFlash {
	RawFlashGeometry geometry;


	RawFlashGeometry GetGeometry() const override {
		return geometry;
	}


	ResultStatus Identify(RawFlashIdentity& identity) override {
		(void)identity;
		return ResultStatus::ok;
	}


	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		(void)address;
		(void)data;
		return ResultStatus::ok;
	}


	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		(void)address;
		(void)data;
		return ResultStatus::ok;
	}


	ResultStatus Erase(RawFlashAddress address) override {
		(void)address;
		return ResultStatus::ok;
	}


	ResultStatus EraseAll() override {
		return ResultStatus::notSupported;
	}


	bool IsBusy() override {
		return false;
	}


	ResultStatus WaitReady(uint32 timeoutMs) override {
		(void)timeoutMs;
		return ResultStatus::ok;
	}
};


GeometryFake Geometry(uint64 capacity, uint32 eraseSize, uint32 programSize) {
	GeometryFake fake;
	fake.geometry.capacity = capacity;
	fake.geometry.addressUnit = 1;
	fake.geometry.programSize = programSize;
	fake.geometry.eraseSize = eraseSize;
	return fake;
}


// A 16 MiB W25Q128JV on the plain SPI bus, initialised.
struct Part {
	SimNorFixture fixture;
	SimSpiNor chip;
	SpiFlashBus<SimSpiNor> bus;
	SpiNor<Address3> flash;


	explicit Part(uint8 protection = 0) : fixture(MakeFixture(protection)), chip(fixture), bus(chip), flash(bus, MakeConfig()) {
		flash.Init();
	}


	static SimNorFixture MakeFixture(uint8 protection) {
		SimNorFixture result;
		result.capacity = static_cast<uint32>(SpiNorIC::W25Q128JV.capacity);
		result.jedecId = SpiNorIC::W25Q128JV.jedecId;
		result.deviceId = 0x17;
		result.protection = protection;
		result.timing = SimNorTiming::Typical();
		return result;
	}


	static SpiNor<Address3>::Config MakeConfig() {
		SpiNor<Address3>::Config config;
		config.part = &SpiNorIC::W25Q128JV;
		return config;
	}
};


RawFlashBlockDevice::Config BlockSize(uint32 size) {
	RawFlashBlockDevice::Config config;
	config.blockSize = size;
	return config;
}


std::vector<uint8> Pattern(std::size_t count, uint8 seed) {
	std::vector<uint8> data(count, 0);
	for (std::size_t index = 0; index < count; index++) {
		data[index] = static_cast<uint8>(seed + index);
	}
	return data;
}


// The bytes of the array from offset, for count bytes.
std::vector<uint8> Bytes(const SimSpiNor& chip, uint32 offset, std::size_t count) {
	std::span<const uint8> array = chip.Array();
	return std::vector<uint8>(array.begin() + offset, array.begin() + offset + count);
}


// Attach refuses a part that is not initialised, an erase unit that is not 4 KB, and a program unit that does not divide 4 KB.
void TestAttachGeometryRefusals() {
	GeometryFake empty = Geometry(0, 4096, 256);
	RawFlashBlockDevice noPart(empty, BlockSize(512));
	RB_EQ(noPart.Attach(), ResultStatus::noInit);

	GeometryFake bigErase = Geometry(16u * 1024u * 1024u, 65536, 256);
	RawFlashBlockDevice wideErase(bigErase, BlockSize(512));
	RB_EQ(wideErase.Attach(), ResultStatus::invalidParameter);

	GeometryFake oddProgram = Geometry(16u * 1024u * 1024u, 4096, 300);
	RawFlashBlockDevice oddPage(oddProgram, BlockSize(512));
	RB_EQ(oddPage.Attach(), ResultStatus::invalidParameter);
}


// The block sizes of the rule: a divisor of 4096 from 512, or a multiple of 4096 up to 64 KiB. Others are refused.
void TestBlockSizeRule() {
	const uint32 accepted[] = { 512, 1024, 2048, 4096, 8192, 16384, 65536 };
	for (uint32 size : accepted) {
		GeometryFake fake = Geometry(16u * 1024u * 1024u, 4096, 256);
		RawFlashBlockDevice disk(fake, BlockSize(size));
		RB_EQ(disk.Attach(), ResultStatus::ok);
		RB_EQ(disk.GetBlockSize(), size);
		RB_EQ(disk.GetBlockCount(), (16u * 1024u * 1024u) / size);
	}

	const uint32 refused[] = { 0, 128, 256, 1536, 6144, 131072, 66048 };
	for (uint32 size : refused) {
		GeometryFake fake = Geometry(16u * 1024u * 1024u, 4096, 256);
		RawFlashBlockDevice disk(fake, BlockSize(size));
		RB_EQ(disk.Attach(), ResultStatus::invalidParameter);
	}
}


// A count of 2^32 blocks or more is refused; a count of 2^32 - 1 is accepted. At 512 bytes, 2^32 blocks is 2 TiB.
void TestBlockCountLimit() {
	uint64 fourGiBlocks = static_cast<uint64>(1) << 32;

	GeometryFake fake = Geometry(fourGiBlocks * 512, 4096, 256);
	RawFlashBlockDevice big(fake, BlockSize(512));
	RB_EQ(big.Attach(), ResultStatus::notSupported);

	GeometryFake justUnder = Geometry((fourGiBlocks - 1) * 512, 4096, 256);
	RawFlashBlockDevice underDisk(justUnder, BlockSize(512));
	RB_EQ(underDisk.Attach(), ResultStatus::ok);
	RB_EQ(underDisk.GetBlockCount(), 0xFFFFFFFFu);

	GeometryFake fitting = Geometry(static_cast<uint64>(1) << 32, 4096, 256);
	RawFlashBlockDevice fits(fitting, BlockSize(4096));
	RB_EQ(fits.Attach(), ResultStatus::ok);
	RB_EQ(fits.GetBlockCount(), 0x100000u);
}


// The block range is compared without a wrap. A count of 2^32 - 1 blocks has its last block at 0xFFFFFFFE; two blocks from
// 0xFFFFFFFE are out of range, and one block from there is inside.
void TestBlockRangeNoWrap() {
	uint64 capacity = static_cast<uint64>(0xFFFFFFFFu) * 512;
	GeometryFake fake = Geometry(capacity, 4096, 256);
	RawFlashBlockDevice disk(fake, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);
	RB_EQ(disk.GetBlockCount(), 0xFFFFFFFFu);

	std::vector<uint8> two(1024, 0);
	RB_EQ(disk.Read(0xFFFFFFFEu, two), ResultStatus::outOfRange);
	std::vector<uint8> one(512, 0);
	RB_EQ(disk.Read(0xFFFFFFFEu, one), ResultStatus::ok);
}


// Eight sequential 512-byte blocks are one 4 KB unit: one erase at the sync.
void TestSequentialBlocksShareOneErase() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);

	for (uint32 block = 0; block < 8; block++) {
		std::vector<uint8> data = Pattern(512, static_cast<uint8>(block));
		RB_EQ(disk.Write(block, data), ResultStatus::ok);
	}
	RB_EQ(part.chip.Counters().sectorErases, 0);

	RB_EQ(disk.Sync(), ResultStatus::ok);
	RB_EQ(part.chip.Counters().sectorErases, 1);
	RB_EQ(part.chip.Counters().programs, 16);
	RB_EQ(part.chip.Counters().reads, 1);
}


// A sector visited twice costs two erases: a write to another unit flushes the first, and the return loads the first again.
void TestRevisitCostsAnotherErase() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);

	std::vector<uint8> data = Pattern(512, 0x10);
	RB_EQ(disk.Write(0, data), ResultStatus::ok);
	RB_EQ(disk.Write(8, data), ResultStatus::ok);
	RB_EQ(part.chip.Counters().sectorErases, 1);

	RB_EQ(disk.Write(1, data), ResultStatus::ok);
	RB_EQ(part.chip.Counters().sectorErases, 2);
	RB_EQ(part.chip.Counters().reads, 3);

	RB_EQ(disk.Sync(), ResultStatus::ok);
	RB_EQ(part.chip.Counters().sectorErases, 3);
}


// A read sees the buffered bytes before the sync, and the array after it.
void TestReadSeesBuffer() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);

	std::vector<uint8> data = Pattern(512, 0x40);
	RB_EQ(disk.Write(2, data), ResultStatus::ok);

	std::vector<uint8> readBack(512, 0);
	RB_EQ(disk.Read(2, readBack), ResultStatus::ok);
	RB_EQ(readBack == data, 1);
	RB_EQ(part.chip.Array()[1024], 0xFF);

	RB_EQ(disk.Sync(), ResultStatus::ok);
	RB_EQ(Bytes(part.chip, 1024, 512) == data, 1);
}


// A partial write over old data keeps the rest of the unit: the unit is loaded, the block is changed, and the unit is written back.
void TestPartialWriteKeepsRest() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);

	std::vector<uint8> old = Pattern(4096, 0x01);
	RB_EQ(disk.Write(0, old), ResultStatus::ok);
	RB_EQ(disk.Sync(), ResultStatus::ok);

	std::vector<uint8> fresh = Pattern(512, 0xA0);
	RB_EQ(disk.Write(3, fresh), ResultStatus::ok);
	RB_EQ(disk.Sync(), ResultStatus::ok);

	std::vector<uint8> unit = Bytes(part.chip, 0, 4096);
	RB_EQ(std::vector<uint8>(unit.begin() + 1536, unit.begin() + 2048) == fresh, 1);
	RB_EQ(unit[0], 0x01);
	RB_EQ(unit[1535], static_cast<uint8>(0x01 + 1535));
	RB_EQ(unit[2048], static_cast<uint8>(0x01 + 2048));
}


// A write of a whole 4 KB block costs one erase and 16 programs at the sync, and it reads nothing.
void TestWholeUnitWriteNoRead() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(4096));
	RB_EQ(disk.Attach(), ResultStatus::ok);

	std::vector<uint8> data = Pattern(4096, 0x33);
	RB_EQ(disk.Write(5, data), ResultStatus::ok);
	RB_EQ(part.chip.Counters().reads, 0);

	RB_EQ(disk.Sync(), ResultStatus::ok);
	RB_EQ(part.chip.Counters().sectorErases, 1);
	RB_EQ(part.chip.Counters().programs, 16);
	RB_EQ(part.chip.Counters().reads, 0);
	RB_EQ(Bytes(part.chip, 5 * 4096, 4096) == data, 1);
}


// A multiple of the unit is written through: an 8 KB block is two erases and 32 programs, and no buffer or read is used.
void TestMultipleOfUnitWritesThrough() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(8192));
	RB_EQ(disk.Attach(), ResultStatus::ok);

	std::vector<uint8> data = Pattern(8192, 0x55);
	RB_EQ(disk.Write(1, data), ResultStatus::ok);
	RB_EQ(part.chip.Counters().sectorErases, 2);
	RB_EQ(part.chip.Counters().programs, 32);
	RB_EQ(part.chip.Counters().reads, 0);
	RB_EQ(Bytes(part.chip, 8192, 8192) == data, 1);

	RB_EQ(disk.Sync(), ResultStatus::ok);
	RB_EQ(part.chip.Counters().sectorErases, 2);
}


// A sync with nothing dirty sends no command.
void TestSyncWithoutDirtyIsSilent() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);
	uint32 before = part.chip.Counters().commands;
	RB_EQ(disk.Sync(), ResultStatus::ok);
	RB_EQ(part.chip.Counters().commands, before);
}


// A range past the last block is outOfRange, and data that is not a whole number of blocks is invalidParameter.
void TestRangeArguments() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);
	uint32 last = disk.GetBlockCount();

	std::vector<uint8> one = Pattern(512, 0);
	RB_EQ(disk.Write(last, one), ResultStatus::outOfRange);

	std::vector<uint8> odd(100, 0);
	RB_EQ(disk.Write(0, odd), ResultStatus::invalidParameter);

	std::vector<uint8> edge(512, 0);
	RB_EQ(disk.Read(last - 1, edge), ResultStatus::ok);
	RB_EQ(disk.Read(last, edge), ResultStatus::outOfRange);
}


// A device that is not attached refuses its block calls with noInit.
void TestNotAttached() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	std::vector<uint8> data(512, 0);
	RB_EQ(disk.Read(0, data), ResultStatus::noInit);
	RB_EQ(disk.Write(0, data), ResultStatus::noInit);
	RB_EQ(disk.Sync(), ResultStatus::noInit);
	RB_EQ(disk.GetBlockCount(), 0);
}


// The part answers, so the device is present, and it reports writable (the protection bits are not read here).
void TestPresenceAndWritable() {
	Part part;
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);
	RB_EQ(disk.IsPresent(), ResultStatus::ok);
	RB_EQ(disk.IsReadOnly(), ResultStatus::ok);
}


// The top 256 KB of the part is protected (BP = 001, TB = 0). A buffered write into it succeeds, and the sync that writes it back
// returns readOnly, as the medium is read-only there. The rest of the part still syncs.
void TestProtectedRegionIsReadOnly() {
	Part part(0x04);
	RawFlashBlockDevice disk(part.flash, BlockSize(512));
	RB_EQ(disk.Attach(), ResultStatus::ok);

	const uint32 protectedBlock = disk.GetBlockCount() - 512;
	std::vector<uint8> data = Pattern(512, 0x66);
	RB_EQ(disk.Write(protectedBlock, data), ResultStatus::ok);
	RB_EQ(disk.Sync(), ResultStatus::readOnly);
	RB_EQ(part.chip.Counters().protectedWrite, 0);

	RB_EQ(disk.Write(0, data), ResultStatus::ok);
	RB_EQ(disk.Sync(), ResultStatus::ok);
	RB_EQ(Bytes(part.chip, 0, 512) == data, 1);
}


} // namespace


int main() {
	TestAttachGeometryRefusals();
	TestBlockSizeRule();
	TestBlockCountLimit();
	TestBlockRangeNoWrap();
	TestSequentialBlocksShareOneErase();
	TestRevisitCostsAnotherErase();
	TestReadSeesBuffer();
	TestPartialWriteKeepsRest();
	TestWholeUnitWriteNoRead();
	TestMultipleOfUnitWritesThrough();
	TestSyncWithoutDirtyIsSilent();
	TestRangeArguments();
	TestNotAttached();
	TestPresenceAndWritable();
	TestProtectedRegionIsReadOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRawFlashBlockDevice: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRawFlashBlockDevice: all checks passed\n");
	return 0;
}
