#include <VHAL.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <Drivers/Memory/EEPROM/I2cEeprom.h>
#include <Drivers/Memory/EEPROM/IC/24AA02E48.h>
#include <Drivers/Memory/EEPROM/IC/AT24C256C.h>
#include "RecordTests.h"
#include <cstdio>
#include <cstring>
#include <span>
#include <type_traits>

// Host tests for the EEPROM driver against a fake I2C bus with a 24xx chip model (shim/VHAL.h). The chip models the page wrap,
// the write cycle with NACK while busy, the 7-bit device address, the capacity and the permanently write-protected part that
// ignores a write. The driver is tested through the random-access memory contract, and Record<T> through the same body as the
// PSRAM chip model (RecordTests.h). Each check names the defect it covers.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2cEeprom.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2cEeprom.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define EE_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EE_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


struct Fill128 {
	uint8 bytes[128];
};


struct Fill256 {
	uint8 bytes[256];
};


// The compile-time rules of Record<T>: no conversion to the value or to a Result, no assignment from the value, and no increment or
// decrement. Each one would hide a bus error or make a read-modify-write look atomic.
using RecordU32 = RandomAccess::Record<uint32>;


template<typename T>
concept CanPostIncrement = requires(T record) { record++; };

template<typename T>
concept CanPreIncrement = requires(T record) { ++record; };

template<typename T>
concept CanPostDecrement = requires(T record) { record--; };

template<typename T>
concept CanPreDecrement = requires(T record) { --record; };


static_assert(!std::is_convertible_v<RecordU32, uint32>, "Record<T> must not convert to T");
static_assert(!std::is_assignable_v<RecordU32&, uint32>, "Record<T> must not assign a value");
static_assert(!CanPostIncrement<RecordU32>, "Record<T> must not have a post-increment");
static_assert(!CanPreIncrement<RecordU32>, "Record<T> must not have a pre-increment");
static_assert(!CanPostDecrement<RecordU32>, "Record<T> must not have a post-decrement");
static_assert(!CanPreDecrement<RecordU32>, "Record<T> must not have a pre-decrement");


// The 7-bit address rule: the chip class gives the 7-bit address 0x50 with the pins in bits 2:0, and the bus refuses the
// 8-bit control byte. Capacity and word address come from the chip model.
void TestAddressRule() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	EE_EQ(eeprom.IsMemoryReady(), ResultStatus::ok);
	EE_EQ(bus.lastDevice, 0x50);
	EE_EQ(eeprom.GetCapacity(), 32768);

	Chip24xx pinnedChip(0x54, 32768, 64, 2, 5);
	AI2C pinnedBus(pinnedChip);
	EEPROM::AT24C256C pinned(pinnedBus, false, false, true);
	EE_EQ(pinned.IsMemoryReady(), ResultStatus::ok);
	EE_EQ(pinnedBus.lastDevice, 0x54);

	// A bus check, not a driver check: the shim refuses an 8-bit address as the ESP32 port does. The driver's own refusal is in
	// TestBadAddressIsNotSent.
	EE_EQ(bus.CheckDevice(0xA0), ResultStatus::badAddress);

	uint8 value = 0x5A;
	EE_EQ(eeprom.Write(0x1234, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	EE_EQ(bus.lastDevice, 0x50);
	EE_EQ(bus.lastAddressBytes, 2);
	EE_EQ(chip.memory[0x1234], 0x5A);

	Chip24xx smallChip(0x50, 256, 8, 1, 5, 0x80);
	AI2C smallBus(smallChip);
	EEPROM::Chip24AA02E48 small(smallBus);

	EE_EQ(small.IsMemoryReady(), ResultStatus::ok);
	EE_EQ(smallBus.lastDevice, 0x50);

	uint8 smallValue = 0x33;
	EE_EQ(small.Write(0x10, std::span<const uint8>(&smallValue, 1)), ResultStatus::ok);
	EE_EQ(smallBus.lastAddressBytes, 1);
	EE_EQ(smallChip.memory[0x10], 0x33);
}


// The capacity is the whole device, and the writable range stops at the protected part. A record that fills the writable range is
// placed, one byte more is refused, and a record of the whole device is refused, so a Record never lands in the protected half.
void TestCapacityAndWritableRange() {
	Chip24xx smallChip(0x50, 256, 8, 1, 5, 0x80);
	AI2C smallBus(smallChip);
	EEPROM::Chip24AA02E48 small(smallBus);

	EE_EQ(small.GetCapacity(), 256);

	MemoryRange smallRange = small.GetWritableRange();
	EE_EQ(smallRange.start, 0);
	EE_EQ(smallRange.end, 0x80);

	RandomAccess::BumpAllocator wholeDevice(small, smallRange);
	RandomAccess::Record<Fill256> protectedRecord(wholeDevice);
	EE_EQ(protectedRecord.GetAllocation(), ResultStatus::outOfRange);

	RandomAccess::BumpAllocator allocator(small, smallRange);
	RandomAccess::Record<Fill128> fullRange(allocator);
	EE_EQ(fullRange.GetAllocation(), ResultStatus::ok);
	EE_EQ(fullRange.GetAddress().Value(), 0);

	RandomAccess::Record<uint8> extra(allocator);
	EE_EQ(extra.GetAllocation(), ResultStatus::outOfRange);
	EE_EQ(smallChip.acceptedWrites, 0);
	EE_EQ(smallChip.ignoredWrites, 0);

	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	EE_EQ(eeprom.GetCapacity(), 32768);

	MemoryRange range = eeprom.GetWritableRange();
	EE_EQ(range.start, 0);
	EE_EQ(range.end, 32768);
}


// A write that crosses a 64-byte page edge is split at the edge. The 4-byte word at 62 must land at 62..65, and the bytes at 0
// and 1 must keep their value. Without the split the 24xx model wraps the tail into the start of the page.
void TestPageWrapSplitsAtEdge() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	uint8 pattern[62];
	for (uint32 i = 0; i < 62; i++) {
		pattern[i] = 0xAA;
	}

	EE_EQ(eeprom.Write(0, std::span<const uint8>(pattern, 62)), ResultStatus::ok);

	uint32 value = 0x11223344;
	uint8 expected[4];
	std::memcpy(expected, &value, sizeof(value));

	EE_EQ(eeprom.Write(62, std::span<const uint8>(expected, 4)), ResultStatus::ok);

	EE_EQ(chip.memory[0], 0xAA);
	EE_EQ(chip.memory[1], 0xAA);

	for (uint32 i = 0; i < 4; i++) {
		EE_EQ(chip.memory[62 + i], expected[i]);
	}

	EE_EQ(chip.memory[66], 0xFF);
}


// A raw write of 150 bytes from address 10 covers three pages: 54 bytes, 64 bytes and 32 bytes. Each lands at its own address.
void TestRawWriteSplitsAcrossPages() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	uint8 buffer[150];
	for (uint32 i = 0; i < 150; i++) {
		buffer[i] = static_cast<uint8>(i + 1);
	}

	uint32 before = chip.acceptedWrites;
	EE_EQ(eeprom.Write(10, std::span<const uint8>(buffer, 150)), ResultStatus::ok);
	EE_EQ(chip.acceptedWrites - before, 3);

	for (uint32 i = 0; i < 150; i++) {
		EE_EQ(chip.memory[10 + i], buffer[i]);
	}

	EE_EQ(chip.memory[9], 0xFF);
	EE_EQ(chip.memory[160], 0xFF);
}


// The 24AA02E48 has 8-byte pages, so a 10-byte write from address 4 splits into 4 bytes and 6 bytes.
void TestSmallPageSplit() {
	Chip24xx chip(0x50, 256, 8, 1, 5, 0x80);
	AI2C bus(chip);
	EEPROM::Chip24AA02E48 small(bus);

	uint8 buffer[10];
	for (uint32 i = 0; i < 10; i++) {
		buffer[i] = static_cast<uint8>(0x40 + i);
	}

	uint32 before = chip.acceptedWrites;
	EE_EQ(small.Write(4, std::span<const uint8>(buffer, 10)), ResultStatus::ok);
	EE_EQ(chip.acceptedWrites - before, 2);

	for (uint32 i = 0; i < 10; i++) {
		EE_EQ(chip.memory[4 + i], buffer[i]);
	}

	EE_EQ(chip.memory[3], 0xFF);
	EE_EQ(chip.memory[14], 0xFF);
}


// The write cycle: after a write the driver polls the chip until it acknowledges, so the next write is not NACKed. The chip
// NACKs a write made while it is busy. A chip that stays busy past the datasheet time gives a timeout.
void TestWriteCycleWait() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	uint8 value = 1;
	uint64 start = System::GetMs();
	EE_EQ(eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	EE_EQ(eeprom.Write(1, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	EE_EQ(eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	EE_EXPECT(System::GetMs() - start >= 15);

	uint8 raw = 0x77;
	EE_EQ(bus.WriteByteArray(0x50, 0, 2, &raw, 1), ResultStatus::ok);
	EE_EQ(bus.WriteByteArray(0x50, 0, 2, &raw, 1), ResultStatus::nack);

	System::DelayMs(10);
	chip.writeCycleMs = 50;
	EE_EQ(eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::timeout);
}


// The ACK poll after a write: one probe before the write finds the chip ready. The write leaves the chip busy for 5 ms, and the
// poll probes at 0, 1, 2, 3, 4 and 5 ms after the write. The sixth of them, at the deadline, is the first that acknowledges.
// That is seven probes in all, and the write takes 5 ms.
void TestAckPollCount() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	uint8 value = 1;
	uint64 start = System::GetMs();
	EE_EQ(eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	EE_EQ(System::GetMs() - start, 5);
	EE_EQ(bus.probeCount, 7);
	EE_EQ(bus.writeCallCount, 1);
}


// A write made while the chip is still in an earlier write cycle waits for that cycle first. The write is one bus call, and the
// byte reads back.
void TestBusyChipAtCallTimeIsWaitedOut() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	uint8 earlier = 0x77;
	EE_EQ(bus.WriteByteArray(0x50, 100, 2, &earlier, 1), ResultStatus::ok);

	uint32 before = bus.writeCallCount;
	uint32 value = 0x0A0B0C0D;
	EE_EQ(eeprom.Write(0, std::span<const uint8>(reinterpret_cast<const uint8 *>(&value), sizeof(value))), ResultStatus::ok);
	EE_EQ(bus.writeCallCount - before, 1);

	uint32 stored = 0;
	EE_EQ(eeprom.Read(0, std::span<uint8>(reinterpret_cast<uint8 *>(&stored), sizeof(stored))), ResultStatus::ok);
	EE_EQ(stored, 0x0A0B0C0D);
}


// A chip that stays busy past the driver's 5 ms write cycle gives timeout. The driver makes one write call: the contract has no
// retry, so the caller decides whether to repeat it.
void TestTimeout() {
	Chip24xx chip(0x50, 32768, 64, 2, 50);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	uint8 value = 1;
	uint32 before = bus.writeCallCount;
	EE_EQ(eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::timeout);
	EE_EQ(bus.writeCallCount - before, 1);
}


// A geometry the adapter cannot address is invalidParameter before the bus is called. A zero page size divides by zero, a
// capacity past 65536 bytes wraps the 16-bit word address, and a one-byte word address reaches 256 bytes only.
void TestGeometryIsChecked() {
	Chip24xx chip(0x50, 256, 8, 1, 5);
	AI2C bus(chip);

	EEPROM::Geometry noPage;
	noPage.capacity = 256;
	noPage.pageSize = 0;
	noPage.addressBytes = 1;
	noPage.writeCycleMs = 5;
	EEPROM::I2cEeprom zeroPage(bus, 0x50, noPage);

	uint8 value = 0x5A;
	EE_EQ(zeroPage.IsMemoryReady(), ResultStatus::invalidParameter);
	EE_EQ(zeroPage.Read(0, std::span<uint8>(&value, 1)), ResultStatus::invalidParameter);
	EE_EQ(zeroPage.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::invalidParameter);
	EE_EQ(bus.probeCount, 0);
	EE_EQ(bus.readCallCount, 0);
	EE_EQ(bus.writeCallCount, 0);

	Chip24xx bigChip(0x50, 131072, 64, 2, 5);
	AI2C bigBus(bigChip);

	EEPROM::Geometry tooBig;
	tooBig.capacity = 131072;
	tooBig.pageSize = 64;
	tooBig.addressBytes = 2;
	tooBig.writeCycleMs = 5;
	EEPROM::I2cEeprom wide(bigBus, 0x50, tooBig);

	EE_EQ(wide.Write(65536, std::span<const uint8>(&value, 1)), ResultStatus::invalidParameter);
	EE_EQ(bigChip.acceptedWrites, 0);
	EE_EQ(bigChip.memory[0], 0xFF);

	EEPROM::Geometry narrow;
	narrow.capacity = 512;
	narrow.pageSize = 8;
	narrow.addressBytes = 1;
	narrow.writeCycleMs = 5;
	EEPROM::I2cEeprom narrowEeprom(bus, 0x50, narrow);

	EE_EQ(narrowEeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::invalidParameter);
	EE_EQ(bus.writeCallCount, 0);

	// The page split uses a mask, so a page size that is not a power of two is refused before the bus is called.
	EEPROM::Geometry oddPage;
	oddPage.capacity = 256;
	oddPage.pageSize = 6;
	oddPage.addressBytes = 1;
	oddPage.writeCycleMs = 5;
	EEPROM::I2cEeprom oddPageEeprom(bus, 0x50, oddPage);

	EE_EQ(oddPageEeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::invalidParameter);
	EE_EQ(bus.writeCallCount, 0);
}


// The driver refuses a device address of 0x80 or more before the bus is called, so an 8-bit control byte such as 0xA0 is never
// sent, whatever the port does with it.
void TestBadAddressIsNotSent() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);

	EEPROM::Geometry geometry;
	geometry.capacity = 32768;
	geometry.pageSize = 64;
	geometry.addressBytes = 2;
	geometry.writeCycleMs = 5;
	EEPROM::I2cEeprom eeprom(bus, 0xA0, geometry);

	uint8 value = 0x5A;
	EE_EQ(eeprom.IsMemoryReady(), ResultStatus::badAddress);
	EE_EQ(eeprom.Read(0, std::span<uint8>(&value, 1)), ResultStatus::badAddress);
	EE_EQ(eeprom.Write(0, std::span<const uint8>(&value, 1)), ResultStatus::badAddress);
	EE_EQ(bus.probeCount, 0);
	EE_EQ(bus.readCallCount, 0);
	EE_EQ(bus.writeCallCount, 0);
	EE_EQ(chip.acceptedWrites, 0);
}


// An I2cEeprom cannot be copied, because two copies would hand out the same bytes. A Record<T> is not made from an I2cEeprom by
// conversion, because that would reserve space without a name.
void TestDriverCopyAndConversion() {
	constexpr bool copyable = std::is_copy_constructible_v<EEPROM::AT24C256C>;
	constexpr bool assignable = std::is_copy_assignable_v<EEPROM::AT24C256C>;
	constexpr bool converts = std::is_convertible_v<EEPROM::I2cEeprom &, RecordU32>;
	constexpr bool isMemory = std::is_base_of_v<IRandomAccessMemory, EEPROM::AT24C256C>;

	EE_EXPECT(!copyable);
	EE_EXPECT(!assignable);
	EE_EXPECT(!converts);
	EE_EXPECT(isMemory);
}


// The contract's range rule: a range inside the capacity is accepted and one past it is outOfRange. An empty range at the
// capacity is accepted, and one past the capacity is refused.
void TestRawBounds() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	uint8 buffer[4] = { 0, 0, 0, 0 };

	EE_EQ(eeprom.Read(32766, std::span<uint8>(buffer, 4)), ResultStatus::outOfRange);
	EE_EQ(eeprom.Read(32767, std::span<uint8>(buffer, 2)), ResultStatus::outOfRange);
	EE_EQ(eeprom.Read(32766, std::span<uint8>(buffer, 2)), ResultStatus::ok);
	EE_EQ(eeprom.Read(32768, std::span<uint8>(buffer, 0)), ResultStatus::ok);
	EE_EQ(eeprom.Read(32769, std::span<uint8>(buffer, 0)), ResultStatus::outOfRange);
	EE_EQ(eeprom.Read(32768, std::span<uint8>(buffer, 1)), ResultStatus::outOfRange);

	EE_EQ(eeprom.Write(32767, std::span<const uint8>(buffer, 3)), ResultStatus::outOfRange);
	EE_EQ(eeprom.Write(32767, std::span<const uint8>(buffer, 1)), ResultStatus::ok);
	EE_EQ(eeprom.Write(32768, std::span<const uint8>(buffer, 0)), ResultStatus::ok);
	EE_EQ(chip.acceptedWrites, 1);

	Chip24xx smallChip(0x50, 256, 8, 1, 5, 0x80);
	AI2C smallBus(smallChip);
	EEPROM::Chip24AA02E48 small(smallBus);

	EE_EQ(small.Write(255, std::span<const uint8>(buffer, 2)), ResultStatus::outOfRange);
	EE_EQ(small.Read(255, std::span<uint8>(buffer, 2)), ResultStatus::outOfRange);
}


// The EUI-48 is stored at FAh-FFh in array order: FAh holds the first octet (the OUI) and FFh the last. The read returns
// the six bytes in that order, from address 0xFA with the one-byte word address of the chip.
void TestEui48Read() {
	Chip24xx chip(0x50, 256, 8, 1, 5, 0x80);
	AI2C bus(chip);
	EEPROM::Chip24AA02E48 small(bus);

	const uint8 node[6] = { 0x00, 0x04, 0xA3, 0x12, 0x34, 0x56 };
	for (uint32 i = 0; i < 6; i++) {
		chip.memory[0xFA + i] = node[i];
	}

	uint32 reads = bus.readCallCount;
	Result<MacAddress> eui = small.ReadEui48();
	EE_EXPECT(eui.IsOk());
	if (eui.IsOk()) {
		for (uint32 i = 0; i < 6; i++) {
			EE_EQ(eui.Value().bytes[i], node[i]);
		}
	}

	EE_EQ(bus.readCallCount - reads, 1);
	EE_EQ(bus.lastDevice, 0x50);
	EE_EQ(bus.lastAddress, 0xFA);
	EE_EQ(bus.lastAddressBytes, 1);

	// A read that the bus NACKs is an error, not a zero address.
	bus.forcedNacks = 1;
	Result<MacAddress> failed = small.ReadEui48();
	EE_EXPECT(failed.IsErr());
	EE_EQ(failed.Error(), ResultStatus::nack);
}


// The upper half of the array (80h-FFh) is permanently write-protected, and the chip ignores a write there. The driver refuses
// the write with readOnly before the bus is called, so an ignored write is never reported as ok. The half below the region is
// writable, and a write that spans the edge is refused whole: no part of it reaches the bus.
void TestWriteProtection() {
	Chip24xx chip(0x50, 256, 8, 1, 5, 0x80);
	AI2C bus(chip);
	EEPROM::Chip24AA02E48 small(bus);

	// The model behaves as the datasheet says: a write into the protected part is acknowledged and ignored.
	uint8 ignored = 0x5A;
	EE_EQ(bus.WriteByteArray(0x50, 0x80, 1, &ignored, 1), ResultStatus::ok);
	EE_EQ(chip.ignoredWrites, 1);
	EE_EQ(chip.memory[0x80], 0xFF);

	uint8 value = 0x5A;
	EE_EQ(small.Write(0x7F, std::span<const uint8>(&value, 1)), ResultStatus::ok);
	EE_EQ(bus.lastAddress, 0x7F);
	EE_EQ(chip.memory[0x7F], 0x5A);

	uint32 writes = bus.writeCallCount;
	uint32 probes = bus.probeCount;

	EE_EQ(small.Write(0x80, std::span<const uint8>(&value, 1)), ResultStatus::readOnly);
	EE_EQ(bus.writeCallCount, writes);
	EE_EQ(bus.probeCount, probes);
	EE_EQ(chip.memory[0x80], 0xFF);
	EE_EQ(chip.ignoredWrites, 1);

	uint8 pair[2] = { 0xA5, 0x5A };
	EE_EQ(small.Write(0x7F, std::span<const uint8>(pair, 2)), ResultStatus::readOnly);
	EE_EQ(bus.writeCallCount, writes);
	EE_EQ(bus.probeCount, probes);
	EE_EQ(chip.memory[0x7F], 0x5A);
	EE_EQ(chip.memory[0x80], 0xFF);
	EE_EQ(chip.ignoredWrites, 1);
}


// Record<T> over the EEPROM driver and its chip model, with the same body as the PSRAM chip model.
void TestRecordOverEeprom() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	failureCount += RunRecordTests(eeprom, MemoryRange{ 4, 36 });
}


// Record<T> reports a bus error from the memory contract: a NACKed read is an error Result, and a NACKed write is the status.
void TestRecordBusErrors() {
	Chip24xx chip(0x50, 32768, 64, 2, 5);
	AI2C bus(chip);
	EEPROM::AT24C256C eeprom(bus);

	RandomAccess::BumpAllocator allocator(eeprom, eeprom.GetWritableRange());
	RandomAccess::Record<uint32> record(allocator);
	EE_EQ(record.Set(0x01020304u), ResultStatus::ok);

	bus.forcedNacks = 1;
	Result<uint32> read = record.Get();
	EE_EXPECT(read.IsErr());
	EE_EQ(read.Error(), ResultStatus::nack);

	bus.forcedNacks = 1;
	EE_EQ(record.Set(6), ResultStatus::nack);
}


}


int main() {
	TestAddressRule();
	TestCapacityAndWritableRange();
	TestPageWrapSplitsAtEdge();
	TestRawWriteSplitsAcrossPages();
	TestSmallPageSplit();
	TestWriteCycleWait();
	TestAckPollCount();
	TestBusyChipAtCallTimeIsWaitedOut();
	TestTimeout();
	TestGeometryIsChecked();
	TestBadAddressIsNotSent();
	TestDriverCopyAndConversion();
	TestRawBounds();
	TestEui48Read();
	TestWriteProtection();
	TestRecordOverEeprom();
	TestRecordBusErrors();

	if (failureCount == 0) {
		std::printf("TestI2cEeprom: all checks passed\n");
		return 0;
	}

	std::printf("TestI2cEeprom: %d check(s) failed\n", failureCount);
	return 1;
}
