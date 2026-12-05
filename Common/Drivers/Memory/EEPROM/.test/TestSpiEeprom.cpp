#include <VHAL.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <Drivers/Memory/EEPROM/SpiEeprom.h>
#include <Drivers/Memory/EEPROM/IC/Microchip25xx040A.h>
#include <Drivers/Memory/EEPROM/IC/Microchip25xx256.h>
#include <Drivers/Memory/EEPROM/IC/STM95M02.h>
#include "RecordTests.h"
#include "SimSpiEeprom.h"
#include <cstdio>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

// Host tests of the SPI EEPROM driver against the chip model of SimSpiEeprom.h, which runs under the real SpiFlashBus. The model is
// checked first, rule by rule, on the raw bus; the driver's tests run over it. Each check names the defect it covers. The numbers of the
// model are the datasheets' numbers, written here, so a part file that drifts from them fails TestPartTables.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiEeprom.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiEeprom.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define SP_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define SP_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


using EepromConfig = EEPROM::SpiEeprom::Config;


// The bus between the driver and the SPI bus: it records every transaction the driver sends, and forwards it. The tests read the
// transactions and their clock limits from it.
class TapBus : public IFlashBus {
public:
	SpiFlashBus<SimSpiEeprom>& inner;
	std::vector<FlashTransaction> seen;


	explicit TapBus(SpiFlashBus<SimSpiEeprom>& wrapped): inner(wrapped) {

	}


	FlashLines MaxLines() const override {
		return inner.MaxLines();
	}


	bool SupportsDtr() const override {
		return inner.SupportsDtr();
	}


	uint32 ChipCount() const override {
		return inner.ChipCount();
	}


	bool CanLimitClock() const override {
		return inner.CanLimitClock();
	}


	ResultStatus Command(const FlashTransaction& transaction) override {
		seen.push_back(transaction);
		return inner.Command(transaction);
	}


	ResultStatus Write(const FlashTransaction& transaction, std::span<const uint8> data) override {
		seen.push_back(transaction);
		return inner.Write(transaction, data);
	}


	ResultStatus Read(const FlashTransaction& transaction, std::span<uint8> data) override {
		seen.push_back(transaction);
		return inner.Read(transaction, data);
	}
};


// A chip and the stack over it, in the order of construction: the model, the SPI bus, the tap, and the driver.
struct Rig {
	SimSpiEeprom chip;
	SpiFlashBus<SimSpiEeprom> spi;
	TapBus tap;
	EEPROM::SpiEeprom eeprom;


	Rig(SimSpiEepromFixture fixture, EepromConfig config):
		chip(fixture),
		spi(chip),
		tap(spi),
		eeprom(tap, config)
	{

	}
};


// The datasheet numbers of the three chips the tests run. The write cycle of the M95M02E-F is 3.5 ms, rounded up to the next
// millisecond, so the model and the part file wait 4 ms.
SimSpiEepromFixture Chip040(uint32 maxClockHz) {
	SimSpiEepromFixture fixture;
	fixture.capacity = 512;
	fixture.pageBytes = 16;
	fixture.addressBytes = 1;
	fixture.addressBit8InOpcode = true;
	fixture.writeCycleMs = 5;
	fixture.protectedStart = { 512, 0x180, 0x100, 0 };
	fixture.maxClockHz = maxClockHz;
	return fixture;
}


SimSpiEepromFixture Chip256(uint32 maxClockHz) {
	SimSpiEepromFixture fixture;
	fixture.capacity = 32768;
	fixture.pageBytes = 64;
	fixture.addressBytes = 2;
	fixture.writeCycleMs = 5;
	fixture.protectedStart = { 32768, 0x6000, 0x4000, 0 };
	fixture.maxClockHz = maxClockHz;
	return fixture;
}


SimSpiEepromFixture ChipM95(uint32 maxClockHz) {
	SimSpiEepromFixture fixture;
	fixture.capacity = 262144;
	fixture.pageBytes = 256;
	fixture.addressBytes = 3;
	fixture.writeCycleMs = 4;
	fixture.protectedStart = { 262144, 0x30000, 0x20000, 0 };
	fixture.maxClockHz = maxClockHz;
	return fixture;
}


// A config that names a part, a supply range, and the bus clock. The chip index is 0.
EepromConfig MakeConfig(const SpiEepromChip& part, uint32 supplyMilliVolts, uint32 clockHz) {
	EepromConfig config;
	config.part = &part;
	config.supplyMilliVolts = supplyMilliVolts;
	config.clockHz = clockHz;
	return config;
}


// A raw transaction of the model: an opcode and its address, with no data of its own.
FlashTransaction Raw(uint8 opcode, uint32 address = 0, uint8 addressBytes = 0) {
	FlashTransaction transaction;
	transaction.opcode = opcode;
	transaction.address = address;
	transaction.addressBytes = addressBytes;
	return transaction;
}


// The model rules, on the raw bus. A write without the latch is ignored, a write rolls over inside its page, and a command during a
// write cycle is ignored. Each rule is a breach counter of the model.
void TestModelRules() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 pair[2] = { 0x11, 0x22 };
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x02, 0x0100, 2), std::span<const uint8>(pair, 2)), ResultStatus::ok);
	SP_EQ(rig.chip.pageWrites, 1);
	SP_EQ(rig.chip.array[0x100], 0x11);
	SP_EQ(rig.chip.writeCycles, 1);
	System::DelayMs(5);

	// The latch cleared after the write, so the next write is ignored and counted.
	SP_EQ(rig.spi.Write(Raw(0x02, 0x0050, 2), std::span<const uint8>(pair, 2)), ResultStatus::ok);
	SP_EQ(rig.chip.writeWithoutWel, 1);
	SP_EQ(rig.chip.array[0x50], 0xFF);

	// A write that starts at byte 62 of a 64-byte page rolls over to byte 0 of the page; byte 64 is the next page and is untouched.
	uint8 wrap[4] = { 0xA1, 0xA2, 0xA3, 0xA4 };
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x02, 62, 2), std::span<const uint8>(wrap, 4)), ResultStatus::ok);
	SP_EQ(rig.chip.array[62], 0xA1);
	SP_EQ(rig.chip.array[63], 0xA2);
	SP_EQ(rig.chip.array[0], 0xA3);
	SP_EQ(rig.chip.array[1], 0xA4);
	SP_EQ(rig.chip.array[64], 0xFF);

	// During the write cycle a write latch command is ignored and counted; RDSR still answers with WIP set.
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.chip.ignoredWhileBusy, 1);
	uint8 status = 0;
	SP_EQ(rig.spi.Read(Raw(0x05), std::span<uint8>(&status, 1)), ResultStatus::ok);
	SP_EQ(status & 0x01, 1);

	System::DelayMs(5);
	SP_EQ(rig.spi.Read(Raw(0x05), std::span<uint8>(&status, 1)), ResultStatus::ok);
	SP_EQ(status & 0x01, 0);
}


// The model's block protection: a WRSR sets the BP bits, and a write that reaches the protected part is discarded and counted.
void TestModelProtectionAndA8() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 bp = 0x0A;
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x01), std::span<const uint8>(&bp, 1)), ResultStatus::ok);
	SP_EQ(rig.chip.statusWrites, 1);
	SP_EQ((rig.chip.statusNv >> 2) & 0x03, 2);
	System::DelayMs(5);

	uint8 value = 0x5A;
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x02, 0x4000, 2), std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(rig.chip.protectedWrites, 1);
	SP_EQ(rig.chip.array[0x4000], 0xFF);

	System::DelayMs(5);

	// The byte before the protected start is writable.
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x02, 0x3FFE, 2), std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(rig.chip.array[0x3FFE], 0x5A);
	System::DelayMs(5);

	// The 25xx040 family takes A8 as bit 3 of the opcode: 0x0A writes and 0x0B reads the upper half of its 512 bytes. The bus sends
	// the low byte of the address only, so the address field is 0xF0 for 0x1F0.
	Rig small(Chip040(10000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 4500, 10000000));
	SP_EQ(small.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(small.spi.Write(Raw(0x0A, 0xF0, 1), std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(small.chip.lastOpcode, 0x0A);
	SP_EQ(small.chip.lastAddress, 0x1F0);
	SP_EQ(small.chip.array[0x1F0], 0x5A);
	System::DelayMs(5);
	uint8 read = 0;
	SP_EQ(small.spi.Read(Raw(0x0B, 0xF0, 1), std::span<uint8>(&read, 1)), ResultStatus::ok);
	SP_EQ(small.chip.lastOpcode, 0x0B);
	SP_EQ(read, 0x5A);
}


// The model's clock: a window that runs above the datasheet maximum is counted, and a clock limit on the bus reaches the adapter.
void TestModelWindowClock() {
	Rig rig(Chip256(3000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 status = 0;
	SP_EQ(rig.spi.Read(Raw(0x05), std::span<uint8>(&status, 1)), ResultStatus::ok);
	SP_EQ(rig.chip.windowsAboveMaxClock, 1);

	FlashTransaction limited = Raw(0x05);
	limited.maxClockHz = 3000000;
	SP_EQ(rig.spi.Read(limited, std::span<uint8>(&status, 1)), ResultStatus::ok);
	SP_EQ(rig.chip.windowsAboveMaxClock, 1);
	SP_EQ(rig.chip.setClockCalls, 2);
	SP_EQ(rig.chip.ClockHz(), 50000000);
}


// The driver's bus calls are correct: the address width and the A8 opcode of each part, and no wrong opcode for a part.
void TestAddressRule() {
	Rig small(Chip040(10000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 4500, 10000000));
	SP_EQ(small.eeprom.Init(), ResultStatus::ok);
	uint8 value = 0x33;
	SP_EQ(small.eeprom.Write(0x123, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(small.chip.lastOpcode, 0x0A);
	SP_EQ(small.chip.lastAddressBytes, 1);
	SP_EQ(small.chip.lastAddress, 0x123);
	SP_EQ(small.chip.array[0x123], 0x33);

	uint8 read = 0;
	SP_EQ(small.eeprom.Read(0x1F0, std::span<uint8>(&read, 1)), ResultStatus::ok);
	SP_EQ(small.chip.lastOpcode, 0x0B);
	SP_EQ(small.chip.lastAddress, 0x1F0);
	SP_EQ(small.eeprom.Read(0x0F0, std::span<uint8>(&read, 1)), ResultStatus::ok);
	SP_EQ(small.chip.lastOpcode, 0x03);
	SP_EQ(small.chip.lastAddress, 0x0F0);

	Rig mid(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(mid.eeprom.Init(), ResultStatus::ok);
	SP_EQ(mid.eeprom.Write(0x1234, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(mid.chip.lastOpcode, 0x02);
	SP_EQ(mid.chip.lastAddressBytes, 2);
	SP_EQ(mid.chip.lastAddress, 0x1234);
	SP_EQ(mid.chip.array[0x1234], 0x33);

	Rig big(ChipM95(16000000), MakeConfig(SpiEepromIC::STM95M02, 4500, 16000000));
	SP_EQ(big.eeprom.Init(), ResultStatus::ok);
	SP_EQ(big.eeprom.Write(0x2ABCD, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(big.chip.lastOpcode, 0x02);
	SP_EQ(big.chip.lastAddressBytes, 3);
	SP_EQ(big.chip.lastAddress, 0x2ABCD);
	SP_EQ(big.chip.array[0x2ABCD], 0x33);
}


// The write cycle: after each write the driver polls WIP until it clears. A write of one byte takes the write cycle of 5 ms; the
// first poll is made at once and the last at the deadline, so six polls follow the write. The write sends no status read before it.
void TestWipPollCount() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	uint64 start = System::GetMs();
	uint32 polls = rig.chip.statusReads;
	uint8 value = 1;
	SP_EQ(rig.eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(System::GetMs() - start, 5);
	SP_EQ(rig.chip.statusReads - polls, 6);
	SP_EQ(rig.chip.pageWrites, 1);
}


// A chip that stays busy past its write cycle gives timeout. The driver makes one WRITE; the caller decides whether to repeat it.
void TestWipTimeout() {
	SimSpiEepromFixture slow = Chip256(10000000);
	slow.writeCycleMs = 50;
	Rig rig(slow, MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	uint8 value = 1;
	SP_EQ(rig.eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::timeout);
	SP_EQ(rig.chip.pageWrites, 1);
}


// Init on a chip that is still in a write cycle at start (one left by a reset) waits for it, so no command is sent to the busy chip.
void TestInitWaitsForBusyChip() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 earlier = 0x77;
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x02, 100, 2), std::span<const uint8>(&earlier, 1)), ResultStatus::ok);

	uint64 start = System::GetMs();
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);
	SP_EQ(System::GetMs() - start, 5);
	SP_EQ(rig.chip.ignoredWhileBusy, 0);
	SP_EQ(rig.chip.pageWrites, 1);
}


// A chip that is still busy after a timed-out write is waited for by the next read: the driver sends a status read first, and the read
// returns timeout while the cycle lasts. Once the cycle ends, the read is made without any status read.
void TestReadAfterTimedOutWriteWaits() {
	SimSpiEepromFixture slow = Chip256(10000000);
	slow.writeCycleMs = 50;
	Rig rig(slow, MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	uint8 value = 0x42;
	SP_EQ(rig.eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::timeout);

	uint32 polls = rig.chip.statusReads;
	uint8 read = 0;
	SP_EQ(rig.eeprom.Read(0, std::span<uint8>(&read, 1)), ResultStatus::timeout);
	SP_EQ(rig.chip.statusReads - polls > 0, 1);
	SP_EQ(rig.chip.readsWhileBusy, 0);

	System::DelayMs(50);
	polls = rig.chip.statusReads;
	SP_EQ(rig.eeprom.Read(0, std::span<uint8>(&read, 1)), ResultStatus::ok);
	SP_EQ(read, 0x42);
	SP_EQ(rig.chip.statusReads - polls, 1);
	SP_EQ(rig.chip.readsWhileBusy, 0);
}


// A read after a completed write sends no status read: the write waited for its own cycle, so nothing is pending.
void TestReadAfterCompletedWriteSendsNoStatus() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	uint8 value = 0x31;
	SP_EQ(rig.eeprom.Write(0x20, std::span<const uint8>(&value, 1)), ResultStatus::ok);

	uint32 polls = rig.chip.statusReads;
	size_t sent = rig.tap.seen.size();
	uint8 read = 0;
	SP_EQ(rig.eeprom.Read(0x20, std::span<uint8>(&read, 1)), ResultStatus::ok);
	SP_EQ(read, 0x31);
	SP_EQ(rig.chip.statusReads - polls, 0);
	SP_EQ(rig.tap.seen.size() - sent, 1);
}


// A part with two ranges leaves its third entry as {0, 0}. That entry is unused, so the supply above the second minimum picks the second
// range, and a supply below the first is still refused.
void TestTwoRangePartSkipsUnusedRange() {
	static constexpr SpiEepromChip twoRange{
		.capacity = 512,
		.pageBytes = 16,
		.addressBytes = 1,
		.addressBit8InOpcode = true,
		.writeCycleMs = 5,
		.protectedStart = { 512, 0x180, 0x100, 0 },
		.supplies = {{
			{ 1800, 3000000 },
			{ 2500, 5000000 },
			{ 0, 0 }
		}}
	};

	Rig high(Chip040(10000000), MakeConfig(twoRange, 3000, 10000000));
	SP_EQ(high.eeprom.Init(), ResultStatus::ok);
	SP_EQ(high.tap.seen.size() > 0, 1);
	for (const FlashTransaction& transaction : high.tap.seen) {
		SP_EQ(transaction.maxClockHz, 5000000);
	}

	Rig low(Chip040(10000000), MakeConfig(twoRange, 1799, 10000000));
	SP_EQ(low.eeprom.Init(), ResultStatus::invalidParameter);
}


// The supply in millivolts picks the highest range whose minimum is at or below it. The clock limit of every transaction shows the range
// picked: 1800 mV is the 3 MHz range of the 25xx040A, 2500 mV the 5 MHz, and 4500 mV the 10 MHz. One millivolt below a minimum picks the
// range below, and a supply above the top range takes the top one.
void TestSupplyPicksRange() {
	struct Case {
		uint32 supplyMilliVolts;
		uint32 expectedHz;
	};

	const Case cases[] = {
		{ 1800, 3000000 },
		{ 2499, 3000000 },
		{ 2500, 5000000 },
		{ 4499, 5000000 },
		{ 4500, 10000000 },
		{ 5500, 10000000 }
	};

	for (const Case& entry : cases) {
		Rig rig(Chip040(10000000), MakeConfig(SpiEepromIC::Microchip25xx040A, entry.supplyMilliVolts, 10000000));
		SP_EQ(rig.eeprom.Init(), ResultStatus::ok);
		SP_EQ(rig.tap.seen.size() > 0, 1);
		for (const FlashTransaction& transaction : rig.tap.seen) {
			SP_EQ(transaction.maxClockHz, entry.expectedHz);
		}
	}
}


// A write crosses a page edge and is split there. Ten bytes from 12 in a 16-byte page are two writes; 150 bytes from 10 in a 64-byte
// page are three (54, 64, 32); 300 bytes from 200 in a 256-byte page are two (56, 244).
void TestPageSplit() {
	Rig small(Chip040(10000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 4500, 10000000));
	SP_EQ(small.eeprom.Init(), ResultStatus::ok);
	uint8 ten[10];
	for (uint32 index = 0; index < 10; index++) {
		ten[index] = static_cast<uint8>(0x40 + index);
	}

	uint32 before = small.chip.pageWrites;
	SP_EQ(small.eeprom.Write(12, std::span<const uint8>(ten, 10)), ResultStatus::ok);
	SP_EQ(small.chip.pageWrites - before, 2);
	for (uint32 index = 0; index < 10; index++) {
		SP_EQ(small.chip.array[12 + index], ten[index]);
	}
	SP_EQ(small.chip.array[11], 0xFF);
	SP_EQ(small.chip.array[22], 0xFF);

	Rig mid(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(mid.eeprom.Init(), ResultStatus::ok);
	uint8 buffer[150];
	for (uint32 index = 0; index < 150; index++) {
		buffer[index] = static_cast<uint8>(index + 1);
	}

	before = mid.chip.pageWrites;
	SP_EQ(mid.eeprom.Write(10, std::span<const uint8>(buffer, 150)), ResultStatus::ok);
	SP_EQ(mid.chip.pageWrites - before, 3);
	for (uint32 index = 0; index < 150; index++) {
		SP_EQ(mid.chip.array[10 + index], buffer[index]);
	}
	SP_EQ(mid.chip.array[9], 0xFF);
	SP_EQ(mid.chip.array[160], 0xFF);

	Rig big(ChipM95(16000000), MakeConfig(SpiEepromIC::STM95M02, 4500, 16000000));
	SP_EQ(big.eeprom.Init(), ResultStatus::ok);
	static uint8 wide[300];
	for (uint32 index = 0; index < 300; index++) {
		wide[index] = static_cast<uint8>(index * 3);
	}

	before = big.chip.pageWrites;
	SP_EQ(big.eeprom.Write(200, std::span<const uint8>(wide, 300)), ResultStatus::ok);
	SP_EQ(big.chip.pageWrites - before, 2);
	for (uint32 index = 0; index < 300; index++) {
		SP_EQ(big.chip.array[200 + index], wide[index]);
	}
	SP_EQ(big.chip.array[199], 0xFF);
	SP_EQ(big.chip.array[500], 0xFF);
}


// The last byte of the array is writable and a write past it is refused by the range check before the bus is called.
void TestLastByteAndRange() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);
	SP_EQ(rig.eeprom.GetCapacity(), 32768);

	uint8 value = 0x9C;
	uint8 pair[2] = { 0x01, 0x02 };
	SP_EQ(rig.eeprom.Write(32767, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(rig.chip.array[32767], 0x9C);

	size_t sent = rig.tap.seen.size();
	SP_EQ(rig.eeprom.Write(32767, std::span<const uint8>(pair, 2)), ResultStatus::outOfRange);
	SP_EQ(rig.eeprom.Write(32768, std::span<const uint8>(&value, 1)), ResultStatus::outOfRange);
	SP_EQ(rig.eeprom.Read(32767, std::span<uint8>(pair, 2)), ResultStatus::outOfRange);
	SP_EQ(rig.tap.seen.size(), sent);

	SP_EQ(rig.eeprom.Write(32768, std::span<const uint8>(&value, 0)), ResultStatus::ok);
	SP_EQ(rig.eeprom.Read(32768, std::span<uint8>(pair, 0)), ResultStatus::ok);
	SP_EQ(rig.tap.seen.size(), sent);
}


// Before Init the capacity is 0, and the calls that need the part return noInit without a bus call.
void TestNoInitBeforeInit() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 value = 1;
	SP_EQ(rig.eeprom.GetCapacity(), 0);
	SP_EQ(rig.eeprom.GetWritableRange().start, 0);
	SP_EQ(rig.eeprom.GetWritableRange().end, 0);
	SP_EQ(rig.eeprom.Read(0, std::span<uint8>(&value, 1)), ResultStatus::noInit);
	SP_EQ(rig.eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::noInit);
	SP_EQ(rig.eeprom.SetProtection(1), ResultStatus::noInit);
	SP_EQ(rig.tap.seen.size(), 0);
}


// Init reads the block protect bits that the chip holds, and the writable range ends at the protected start of that code.
void TestInitReadsProtection() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 bp = 0x08;
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x01), std::span<const uint8>(&bp, 1)), ResultStatus::ok);
	System::DelayMs(5);

	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);
	SP_EQ(rig.eeprom.GetWritableRange().start, 0);
	SP_EQ(rig.eeprom.GetWritableRange().end, 0x4000);
}


// A write into the protected part is refused with readOnly before any bus call. The last byte of a write decides it: a write that
// ends at the protected start is refused, and a write that ends one byte before it is written.
void TestProtectedWriteIsRefused() {
	Rig rig(Chip040(10000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 4500, 10000000));

	uint8 quarter = 0x04;
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x01), std::span<const uint8>(&quarter, 1)), ResultStatus::ok);
	System::DelayMs(5);

	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);
	SP_EQ(rig.eeprom.GetWritableRange().end, 0x180);

	uint8 pair[2] = { 0xA5, 0x5A };
	size_t sent = rig.tap.seen.size();
	uint32 writes = rig.chip.pageWrites;

	SP_EQ(rig.eeprom.Write(0x17E, std::span<const uint8>(pair, 2)), ResultStatus::ok);
	SP_EQ(rig.chip.array[0x17F], 0x5A);
	SP_EQ(rig.chip.pageWrites - writes, 1);

	sent = rig.tap.seen.size();
	SP_EQ(rig.eeprom.Write(0x17F, std::span<const uint8>(pair, 2)), ResultStatus::readOnly);
	SP_EQ(rig.tap.seen.size(), sent);
	SP_EQ(rig.chip.array[0x17F], 0x5A);
	SP_EQ(rig.eeprom.Write(0x180, std::span<const uint8>(pair, 1)), ResultStatus::readOnly);
	SP_EQ(rig.tap.seen.size(), sent);
	SP_EQ(rig.chip.protectedWrites, 0);

	uint8 read = 0;
	SP_EQ(rig.eeprom.Read(0x180, std::span<uint8>(&read, 1)), ResultStatus::ok);
	SP_EQ(read, 0xFF);
}


// SetProtection writes the BP bits through WRSR and keeps the bit above them. Codes 0 to 3 give the four protected starts of the
// datasheet; a code above 3 is invalidParameter with no bus call.
void TestSetProtection() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 wpen = 0x80;
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x01), std::span<const uint8>(&wpen, 1)), ResultStatus::ok);
	System::DelayMs(5);
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	SP_EQ(rig.eeprom.SetProtection(1), ResultStatus::ok);
	SP_EQ(rig.eeprom.GetWritableRange().end, 0x6000);
	SP_EQ((rig.chip.statusNv >> 2) & 0x03, 1);
	SP_EQ(rig.chip.statusNv & 0x80, 0x80);

	SP_EQ(rig.eeprom.SetProtection(2), ResultStatus::ok);
	SP_EQ(rig.eeprom.GetWritableRange().end, 0x4000);
	SP_EQ(rig.eeprom.SetProtection(3), ResultStatus::ok);
	SP_EQ(rig.eeprom.GetWritableRange().end, 0);
	SP_EQ(rig.eeprom.SetProtection(0), ResultStatus::ok);
	SP_EQ(rig.eeprom.GetWritableRange().end, 32768);

	size_t sent = rig.tap.seen.size();
	SP_EQ(rig.eeprom.SetProtection(4), ResultStatus::invalidParameter);
	SP_EQ(rig.tap.seen.size(), sent);
	SP_EQ(rig.eeprom.GetWritableRange().end, 32768);
}


// The W pin low with bit 7 set discards WRSR. SetProtection reads the bits back after the write cycle, so the refusal is readOnly and
// the writable range stays as it was.
void TestSetProtectionReadBack() {
	Rig rig(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));

	uint8 wpen = 0x80;
	SP_EQ(rig.spi.Command(Raw(0x06)), ResultStatus::ok);
	SP_EQ(rig.spi.Write(Raw(0x01), std::span<const uint8>(&wpen, 1)), ResultStatus::ok);
	System::DelayMs(5);
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	rig.chip.writeProtectPinLow = true;
	SP_EQ(rig.eeprom.SetProtection(2), ResultStatus::readOnly);
	SP_EQ(rig.chip.blockedStatusWrites, 1);
	SP_EQ(rig.eeprom.GetWritableRange().end, 32768);
}


// The clock of a bus that can limit it: every transaction carries the part's maximum for the supply range, and the window runs at
// the lower of that and the bus clock. The bus clock is restored after each window.
void TestClockLimitOnLimitingBus() {
	Rig rig(Chip040(10000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 4500, 10000000));
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	uint8 value = 0x21;
	SP_EQ(rig.eeprom.Write(0x10, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(rig.chip.setClockCalls > 0, 1);
	SP_EQ(rig.chip.windowsAboveMaxClock, 0);
	SP_EQ(rig.chip.ClockHz(), 50000000);
	for (const FlashTransaction& transaction : rig.tap.seen) {
		SP_EQ(transaction.maxClockHz, 10000000);
	}

	// The lowest range of the 25xx040 family is 3 MHz, and the limit follows the range named in the configuration.
	Rig low(Chip040(3000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 1800, 3000000));
	SP_EQ(low.eeprom.Init(), ResultStatus::ok);
	SP_EQ(low.eeprom.Write(0x10, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(low.chip.windowsAboveMaxClock, 0);
	for (const FlashTransaction& transaction : low.tap.seen) {
		SP_EQ(transaction.maxClockHz, 3000000);
	}

	// On a limiting bus the configured clock is not compared with the limit, because the bus lowers each window to it.
	Rig fast(Chip040(3000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 1800, 50000000));
	SP_EQ(fast.eeprom.Init(), ResultStatus::ok);
}


// The clock of a bus that cannot limit it: the bus sends no limit, and Init refuses a configured clock above the range's maximum.
void TestClockOnNonLimitingBus() {
	SimSpiEepromFixture fixture = Chip040(3000000);
	fixture.reportsClock = false;
	fixture.startClockHz = 3000000;

	Rig high(fixture, MakeConfig(SpiEepromIC::Microchip25xx040A, 1800, 3000001));
	SP_EQ(high.eeprom.Init(), ResultStatus::invalidParameter);
	SP_EQ(high.tap.seen.size(), 0);

	Rig equal(fixture, MakeConfig(SpiEepromIC::Microchip25xx040A, 1800, 3000000));
	SP_EQ(equal.eeprom.Init(), ResultStatus::ok);

	uint8 value = 0x66;
	SP_EQ(equal.eeprom.Write(0x20, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	SP_EQ(equal.chip.setClockCalls, 0);
	SP_EQ(equal.chip.windowsAboveMaxClock, 0);
	for (const FlashTransaction& transaction : equal.tap.seen) {
		SP_EQ(transaction.maxClockHz, 0);
	}

	// The range of each part is its own: the 25xx256 at its 10 MHz range takes 10 MHz and refuses 10 MHz plus one.
	SimSpiEepromFixture top = Chip256(10000000);
	top.reportsClock = false;
	Rig topOk(top, MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(topOk.eeprom.Init(), ResultStatus::ok);
	Rig topHigh(top, MakeConfig(SpiEepromIC::Microchip25xx256, 2, 10000001));
	SP_EQ(topHigh.eeprom.Init(), ResultStatus::invalidParameter);
}


// Each refusal of the configuration is invalidParameter, and it is refused before the bus is called.
void TestConfigRefusals() {
	SpiEepromChip noPage = SpiEepromIC::Microchip25xx040A;
	noPage.pageBytes = 0;
	SpiEepromChip oddPage = SpiEepromIC::Microchip25xx040A;
	oddPage.pageBytes = 24;
	SpiEepromChip noAddress = SpiEepromIC::Microchip25xx040A;
	noAddress.addressBytes = 0;
	SpiEepromChip fourAddress = SpiEepromIC::Microchip25xx256;
	fourAddress.addressBytes = 4;
	SpiEepromChip a8Wide = SpiEepromIC::Microchip25xx040A;
	a8Wide.addressBytes = 2;
	SpiEepromChip noA8 = SpiEepromIC::Microchip25xx040A;
	noA8.addressBit8InOpcode = false;
	SpiEepromChip noCapacity = SpiEepromIC::Microchip25xx040A;
	noCapacity.capacity = 0;
	SpiEepromChip noCycle = SpiEepromIC::Microchip25xx040A;
	noCycle.writeCycleMs = 0;
	SpiEepromChip noClock = SpiEepromIC::Microchip25xx040A;
	noClock.supplies[0].maxClockHz = 0;
	SpiEepromChip wide = SpiEepromIC::Microchip25xx256;
	wide.capacity = 65537;

	SimSpiEepromFixture fixture = Chip040(10000000);

	Rig none(fixture, EepromConfig{});
	SP_EQ(none.eeprom.Init(), ResultStatus::invalidParameter);

	Rig chipIndex(fixture, EepromConfig{ .part = &SpiEepromIC::Microchip25xx040A, .supplyMilliVolts = 4500, .clockHz = 10000000, .chipIndex = 1 });
	SP_EQ(chipIndex.eeprom.Init(), ResultStatus::invalidParameter);

	Rig range(fixture, MakeConfig(SpiEepromIC::Microchip25xx040A, 1799, 10000000));
	SP_EQ(range.eeprom.Init(), ResultStatus::invalidParameter);

	Rig supplyZero(fixture, MakeConfig(SpiEepromIC::Microchip25xx040A, 0, 10000000));
	SP_EQ(supplyZero.eeprom.Init(), ResultStatus::invalidParameter);
	SP_EQ(supplyZero.tap.seen.size(), 0);

	Rig zeroClock(fixture, MakeConfig(SpiEepromIC::Microchip25xx040A, 2, 0));
	SP_EQ(zeroClock.eeprom.Init(), ResultStatus::invalidParameter);

	Rig pageZero(fixture, MakeConfig(noPage, 4500, 10000000));
	SP_EQ(pageZero.eeprom.Init(), ResultStatus::invalidParameter);

	Rig pageOdd(fixture, MakeConfig(oddPage, 4500, 10000000));
	SP_EQ(pageOdd.eeprom.Init(), ResultStatus::invalidParameter);

	Rig addressZero(fixture, MakeConfig(noAddress, 4500, 10000000));
	SP_EQ(addressZero.eeprom.Init(), ResultStatus::invalidParameter);

	Rig addressFour(fixture, MakeConfig(fourAddress, 4500, 10000000));
	SP_EQ(addressFour.eeprom.Init(), ResultStatus::invalidParameter);

	Rig a8Two(fixture, MakeConfig(a8Wide, 4500, 10000000));
	SP_EQ(a8Two.eeprom.Init(), ResultStatus::invalidParameter);

	Rig oneByteFull(fixture, MakeConfig(noA8, 4500, 10000000));
	SP_EQ(oneByteFull.eeprom.Init(), ResultStatus::invalidParameter);

	Rig noCapacityRig(fixture, MakeConfig(noCapacity, 4500, 10000000));
	SP_EQ(noCapacityRig.eeprom.Init(), ResultStatus::invalidParameter);

	Rig cycleZero(fixture, MakeConfig(noCycle, 4500, 10000000));
	SP_EQ(cycleZero.eeprom.Init(), ResultStatus::invalidParameter);

	Rig clockZeroLimit(fixture, MakeConfig(noClock, 1800, 3000000));
	SP_EQ(clockZeroLimit.eeprom.Init(), ResultStatus::invalidParameter);

	Rig twoByteFull(Chip256(10000000), MakeConfig(wide, 4500, 10000000));
	SP_EQ(twoByteFull.eeprom.Init(), ResultStatus::invalidParameter);

	SP_EQ(none.tap.seen.size() + chipIndex.tap.seen.size() + range.tap.seen.size() + zeroClock.tap.seen.size(), 0);
	SP_EQ(pageZero.tap.seen.size() + pageOdd.tap.seen.size() + addressZero.tap.seen.size(), 0);
	SP_EQ(addressFour.tap.seen.size() + a8Two.tap.seen.size() + oneByteFull.tap.seen.size(), 0);
	SP_EQ(cycleZero.tap.seen.size() + clockZeroLimit.tap.seen.size() + twoByteFull.tap.seen.size(), 0);
	SP_EQ(noCapacityRig.tap.seen.size(), 0);
}


// The part files carry the numbers of the datasheets the model is written with. Each value cites its table in the part file.
void TestPartTables() {
	const SpiEepromChip& small = SpiEepromIC::Microchip25xx040A;
	SP_EQ(small.capacity, 512);
	SP_EQ(small.pageBytes, 16);
	SP_EQ(small.addressBytes, 1);
	SP_EQ(small.addressBit8InOpcode, 1);
	SP_EQ(small.writeCycleMs, 5);
	SP_EQ(small.protectedStart[0], 512);
	SP_EQ(small.protectedStart[1], 0x180);
	SP_EQ(small.protectedStart[2], 0x100);
	SP_EQ(small.protectedStart[3], 0);
	SP_EQ(small.supplies[0].minMilliVolts, 1800);
	SP_EQ(small.supplies[0].maxClockHz, 3000000);
	SP_EQ(small.supplies[1].minMilliVolts, 2500);
	SP_EQ(small.supplies[1].maxClockHz, 5000000);
	SP_EQ(small.supplies[2].minMilliVolts, 4500);
	SP_EQ(small.supplies[2].maxClockHz, 10000000);

	const SpiEepromChip& mid = SpiEepromIC::Microchip25xx256;
	SP_EQ(mid.capacity, 32768);
	SP_EQ(mid.pageBytes, 64);
	SP_EQ(mid.addressBytes, 2);
	SP_EQ(mid.addressBit8InOpcode, 0);
	SP_EQ(mid.writeCycleMs, 5);
	SP_EQ(mid.protectedStart[1], 0x6000);
	SP_EQ(mid.protectedStart[2], 0x4000);
	SP_EQ(mid.supplies[0].maxClockHz, 3000000);
	SP_EQ(mid.supplies[1].maxClockHz, 5000000);
	SP_EQ(mid.supplies[2].maxClockHz, 10000000);

	const SpiEepromChip& big = SpiEepromIC::STM95M02;
	SP_EQ(big.capacity, 262144);
	SP_EQ(big.pageBytes, 256);
	SP_EQ(big.addressBytes, 3);
	SP_EQ(big.writeCycleMs, 4);
	SP_EQ(big.protectedStart[1], 0x30000);
	SP_EQ(big.protectedStart[2], 0x20000);
	SP_EQ(big.protectedStart[3], 0);
	SP_EQ(big.supplies[0].maxClockHz, 5000000);
	SP_EQ(big.supplies[1].maxClockHz, 10000000);
	SP_EQ(big.supplies[2].maxClockHz, 16000000);
}


// The driver is not copied, and it is a random-access memory.
void TestDriverCopyAndConversion() {
	constexpr bool copyable = std::is_copy_constructible_v<EEPROM::SpiEeprom>;
	constexpr bool assignable = std::is_copy_assignable_v<EEPROM::SpiEeprom>;
	constexpr bool isMemory = std::is_base_of_v<IRandomAccessMemory, EEPROM::SpiEeprom>;

	SP_EXPECT(!copyable);
	SP_EXPECT(!assignable);
	SP_EXPECT(isMemory);
}


// Record<T> over each part, with the same body as the other chip models (RecordTests.h).
void TestRecordOverEachPart() {
	Rig small(Chip040(10000000), MakeConfig(SpiEepromIC::Microchip25xx040A, 4500, 10000000));
	SP_EQ(small.eeprom.Init(), ResultStatus::ok);
	failureCount += RunRecordTests(small.eeprom, MemoryRange{ 4, 36 });

	Rig mid(Chip256(10000000), MakeConfig(SpiEepromIC::Microchip25xx256, 4500, 10000000));
	SP_EQ(mid.eeprom.Init(), ResultStatus::ok);
	failureCount += RunRecordTests(mid.eeprom, MemoryRange{ 4, 36 });

	Rig big(ChipM95(16000000), MakeConfig(SpiEepromIC::STM95M02, 4500, 16000000));
	SP_EQ(big.eeprom.Init(), ResultStatus::ok);
	failureCount += RunRecordTests(big.eeprom, MemoryRange{ 4, 36 });
}


// A record whose write times out reports the timeout to the caller.
void TestRecordReportsTimeout() {
	SimSpiEepromFixture slow = Chip040(10000000);
	slow.writeCycleMs = 50;
	Rig rig(slow, MakeConfig(SpiEepromIC::Microchip25xx040A, 4500, 10000000));
	SP_EQ(rig.eeprom.Init(), ResultStatus::ok);

	RandomAccess::BumpAllocator allocator(rig.eeprom, rig.eeprom.GetWritableRange());
	RandomAccess::Record<uint32> record(allocator);
	SP_EQ(record.Set(0x01020304u), ResultStatus::timeout);
}


}


int main() {
	TestModelRules();
	TestModelProtectionAndA8();
	TestModelWindowClock();
	TestAddressRule();
	TestWipPollCount();
	TestWipTimeout();
	TestInitWaitsForBusyChip();
	TestReadAfterTimedOutWriteWaits();
	TestReadAfterCompletedWriteSendsNoStatus();
	TestSupplyPicksRange();
	TestTwoRangePartSkipsUnusedRange();
	TestPageSplit();
	TestLastByteAndRange();
	TestNoInitBeforeInit();
	TestInitReadsProtection();
	TestProtectedWriteIsRefused();
	TestSetProtection();
	TestSetProtectionReadBack();
	TestClockLimitOnLimitingBus();
	TestClockOnNonLimitingBus();
	TestConfigRefusals();
	TestPartTables();
	TestDriverCopyAndConversion();
	TestRecordOverEachPart();
	TestRecordReportsTimeout();

	if (failureCount == 0) {
		std::printf("TestSpiEeprom: all checks passed\n");
		return 0;
	}

	std::printf("TestSpiEeprom: %d check(s) failed\n", failureCount);
	return 1;
}
