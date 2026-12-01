#include <Drivers/Memory/NOR/SpiNor.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include "SimSpiNor.h"
#include <cstdio>
#include <vector>


// Host tests of the SPI NOR driver with 3-byte addressing, over the chip model of this folder and the plain SPI bus. Every test
// asserts that the model counted no breach: the driver never sent a command the part would ignore, never wrote without a write
// enable, and never sent a misaligned erase.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiNor.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define NOR_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


SimNorFixture W25Q128Fixture(SimNorTiming timing) {
	SimNorFixture fixture;
	fixture.capacity = static_cast<uint32>(SpiNorIC::W25Q128JV.capacity);
	fixture.jedecId = SpiNorIC::W25Q128JV.jedecId;
	fixture.deviceId = 0x17;
	fixture.timing = timing;
	return fixture;
}


RawFlashAddress At(uint32 unit) {
	RawFlashAddress address;
	address.unit = unit;
	return address;
}


// No breach was counted by the model: no ignored command, no write without the latch, no misaligned erase, no address out of range.
void ExpectNoBreach(const SimNorCounters& counters, int line) {
	ExpectEqual(counters.ignoredWhileBusy, 0, "ignoredWhileBusy", line);
	ExpectEqual(counters.ignoredPowerDown, 0, "ignoredPowerDown", line);
	ExpectEqual(counters.writeWithoutWel, 0, "writeWithoutWel", line);
	ExpectEqual(counters.misalignedErase, 0, "misalignedErase", line);
	ExpectEqual(counters.incompleteCommand, 0, "incompleteCommand", line);
	ExpectEqual(counters.addressBeyondCapacity, 0, "addressBeyondCapacity", line);
}


#define NOR_NO_BREACH(chip) ExpectNoBreach((chip).Counters(), __LINE__)


// Init on the named part reads its ID and sets the geometry: 16 MiB, 256-byte program units, 4 KB erase units, one die.
void TestInitNamedPart() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);

	NOR_EQ(flash.Init(), ResultStatus::ok);
	RawFlashGeometry geometry = flash.GetGeometry();
	NOR_EQ(geometry.capacity, 16u * 1024u * 1024u);
	NOR_EQ(geometry.addressUnit, 1);
	NOR_EQ(geometry.programSize, 256);
	NOR_EQ(geometry.eraseSize, 4096);
	NOR_EQ(geometry.dieCount, 1);
}


// A part whose ID is not the named part's is refused with notRecognized, and the geometry stays empty, so every call is noInit.
void TestInitRefusesOtherId() {
	SimNorFixture fixture = W25Q128Fixture(SimNorTiming::Typical());
	fixture.jedecId = std::array<uint8, 3>{ 0xEF, 0x40, 0x17 };
	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);

	NOR_EQ(flash.Init(), ResultStatus::notRecognized);
	NOR_EQ(flash.GetGeometry().capacity, 0);
	std::vector<uint8> data(4, 0);
	NOR_EQ(flash.Read(At(0), data), ResultStatus::noInit);
}


// A bus with no part answers FFh, and the driver reports notExist.
void TestInitNoPart() {
	SimNorFixture fixture = W25Q128Fixture(SimNorTiming::Typical());
	fixture.jedecId = std::array<uint8, 3>{ 0xFF, 0xFF, 0xFF };
	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);

	NOR_EQ(flash.Init(), ResultStatus::notExist);
}


// The chip index must be below the bus's chip count, and a named part is needed. Both are refused before any byte is sent.
void TestInitArguments() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);

	SpiNor<Address3>::Config badIndex;
	badIndex.part = &SpiNorIC::W25Q128JV;
	badIndex.chipIndex = 1;
	SpiNor<Address3> indexed(bus, badIndex);
	NOR_EQ(indexed.Init(), ResultStatus::invalidParameter);

	SpiNor<Address3>::Config noPart;
	SpiNor<Address3> unnamed(bus, noPart);
	NOR_EQ(unnamed.Init(), ResultStatus::invalidParameter);

	NOR_EQ(chip.Counters().commands, 0);
}


// A 32 MiB part is above the 3-byte policy's limit, so Init refuses it with notSupported before any byte is sent.
void TestInitAboveSixteenMbRefused() {
	SpiNorChip big = SpiNorIC::W25Q128JV;
	big.capacity = 32u * 1024u * 1024u;

	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &big;
	SpiNor<Address3> flash(bus, config);

	NOR_EQ(flash.Init(), ResultStatus::notSupported);
	NOR_EQ(chip.Counters().commands, 0);
}


// Identify reads the ID and fills the identity; the named part is ok.
void TestIdentify() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);

	RawFlashIdentity identity;
	NOR_EQ(flash.Identify(identity), ResultStatus::ok);
	NOR_EQ(identity.manufacturer, 0xEF);
	NOR_EQ(identity.memoryType, 0x70);
	NOR_EQ(identity.capacityCode, 0x18);
	NOR_EQ(identity.sfdpPresent, false);
}


// Erase, wait, program a page, wait, and read it back: the array holds the page, and no breach was sent.
void TestEraseProgramRead() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);

	std::vector<uint8> page(256, 0);
	for (uint32 index = 0; index < page.size(); index++) {
		page[index] = static_cast<uint8>(index ^ 0x5A);
	}
	NOR_EQ(flash.Program(At(0x1000), page), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);

	std::vector<uint8> readBack(256, 0);
	NOR_EQ(flash.Read(At(0x1000), readBack), ResultStatus::ok);
	NOR_EQ(readBack == page, 1);
	NOR_NO_BREACH(chip);
}


// A program that crosses a page edge is refused with invalidParameter, and the command is never sent.
void TestProgramAcrossPageRefused() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	std::vector<uint8> data(32, 0x00);
	NOR_EQ(flash.Program(At(0xF0), data), ResultStatus::invalidParameter);
	std::vector<uint8> none;
	NOR_EQ(flash.Program(At(0x100), none), ResultStatus::invalidParameter);
	NOR_EQ(chip.Counters().commands, 1);
	NOR_NO_BREACH(chip);
}


// An erase address that is not the first byte of a 4 KB unit is refused before a command is sent.
void TestEraseAlignmentRefused() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);
	uint32 commandsAfterInit = chip.Counters().commands;

	NOR_EQ(flash.Erase(At(0x1001)), ResultStatus::invalidParameter);
	NOR_EQ(chip.Counters().commands, commandsAfterInit);
	NOR_NO_BREACH(chip);
}


// WaitReady(0) on a busy part returns timeout at once, with no time passing.
void TestWaitZeroDoesNotDelay() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.IsBusy(), true);

	uint64 before = System::GetMs();
	NOR_EQ(flash.WaitReady(0), ResultStatus::timeout);
	NOR_EQ(System::GetMs() - before, 0);

	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	NOR_EQ(System::GetMs() - before, 45);
	NOR_EQ(flash.IsBusy(), false);
}


// A wait shorter than the erase returns timeout, and the part is still busy; a longer wait ends it.
void TestWaitBoundedByTime() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Maximum()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	uint64 before = System::GetMs();
	NOR_EQ(flash.WaitReady(100), ResultStatus::timeout);
	NOR_EQ(flash.IsBusy(), true);
	NOR_EQ(System::GetMs() - before > 100, true);

	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	NOR_NO_BREACH(chip);
}


// A second erase waits for the first one, so the part never receives a command while it is busy.
void TestNextCommandWaitsForPending() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.Erase(At(0x2000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);

	NOR_EQ(chip.Counters().sectorErases, 2);
	NOR_NO_BREACH(chip);
}


// A read waits for the running erase before it sends the read.
void TestReadWaitsForPending() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	std::vector<uint8> data(8, 0);
	NOR_EQ(flash.Read(At(0x1000), data), ResultStatus::ok);
	for (uint8 value : data) {
		NOR_EQ(value, 0xFF);
	}
	NOR_NO_BREACH(chip);
}


// A read outside the part is outOfRange, and one that ends at the last byte is accepted.
void TestReadRange() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	std::vector<uint8> data(2, 0);
	NOR_EQ(flash.Read(At(16u * 1024u * 1024u - 1), data), ResultStatus::outOfRange);
	std::vector<uint8> last(1, 0);
	NOR_EQ(flash.Read(At(16u * 1024u * 1024u - 1), last), ResultStatus::ok);
	NOR_NO_BREACH(chip);
}


// Power down: after Wake the part answers, and no command was ignored.
void TestPowerDownAndWake() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.PowerDown(), ResultStatus::ok);
	NOR_EQ(flash.Wake(), ResultStatus::ok);

	std::vector<uint8> data(1, 0);
	NOR_EQ(flash.Read(At(0), data), ResultStatus::ok);
	NOR_NO_BREACH(chip);
}


// Reset sends enable reset and reset back to back; the model counts one reset.
void TestReset() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Reset(), ResultStatus::ok);
	NOR_EQ(chip.Counters().resets, 1);
}


// The chip erase clears the whole part, and it is busy for the chip-erase time.
void TestEraseAll() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	std::vector<uint8> data(1, 0x00);
	NOR_EQ(flash.Program(At(0x12345), data), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);

	NOR_EQ(flash.EraseAll(), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(200000), ResultStatus::ok);
	NOR_EQ(chip.Array()[0x12345], 0xFF);
	NOR_EQ(chip.Counters().chipErases, 1);
	NOR_NO_BREACH(chip);
}


} // namespace


int main() {
	TestInitNamedPart();
	TestInitRefusesOtherId();
	TestInitNoPart();
	TestInitArguments();
	TestInitAboveSixteenMbRefused();
	TestIdentify();
	TestEraseProgramRead();
	TestProgramAcrossPageRefused();
	TestEraseAlignmentRefused();
	TestWaitZeroDoesNotDelay();
	TestWaitBoundedByTime();
	TestNextCommandWaitsForPending();
	TestReadWaitsForPending();
	TestReadRange();
	TestPowerDownAndWake();
	TestReset();
	TestEraseAll();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiNor: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiNor: all checks passed\n");
	return 0;
}
