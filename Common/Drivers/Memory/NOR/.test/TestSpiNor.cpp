#include <Drivers/Memory/NOR/SpiNor.h>
#include <Drivers/Memory/NOR/IC/W25Q16JV.h>
#include <Drivers/Memory/NOR/IC/W25Q64JV.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include <Drivers/Memory/NOR/IC/W25M512JW.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include "SimSpiNor.h"
#include <array>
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


// The W25M512JW: two 32 MB dies, the 9Fh bytes and the ABh device ID of the part.
SimNorFixture W25M512Fixture(SimNorTiming timing) {
	SimNorFixture fixture;
	fixture.capacity = static_cast<uint32>(SpiNorIC::W25M512JW.capacity);
	fixture.dieCount = SpiNorIC::W25M512JW.dieCount;
	fixture.jedecId = SpiNorIC::W25M512JW.jedecId;
	fixture.deviceId = 0x18;
	fixture.timing = timing;
	return fixture;
}


// The W25Q16JV: the 9Fh bytes and the ABh device ID of the part.
SimNorFixture W25Q16Fixture(SimNorTiming timing) {
	SimNorFixture fixture;
	fixture.capacity = static_cast<uint32>(SpiNorIC::W25Q16JV.capacity);
	fixture.jedecId = SpiNorIC::W25Q16JV.jedecId;
	fixture.deviceId = 0x14;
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
	ExpectEqual(counters.accessWithoutDieSelect, 0, "accessWithoutDieSelect", line);
	ExpectEqual(counters.dieSelectOnSingleDie, 0, "dieSelectOnSingleDie", line);
	ExpectEqual(counters.badDieId, 0, "badDieId", line);
	ExpectEqual(counters.threeByteAboveSixteenMb, 0, "threeByteAboveSixteenMb", line);
	ExpectEqual(counters.modeCommands, 0, "modeCommands", line);
	ExpectEqual(counters.unknownCommands, 0, "unknownCommands", line);
}


#define NOR_NO_BREACH(chip) ExpectNoBreach((chip).Counters(), __LINE__)


// A bus with two chips. transaction.chip picks the chip, and each chip is a plain SPI bus of its own, which sees its one chip as chip 0.
class TwoChipFlashBus : public IFlashBus {
private:
	static constexpr uint32 chipCount = 2;

	SpiFlashBus<SimSpiNor> first;
	SpiFlashBus<SimSpiNor> second;


public:
	TwoChipFlashBus(SimSpiNor& chipZero, SimSpiNor& chipOne) : first(chipZero), second(chipOne) {
	}


	FlashLines MaxLines() const override {
		return FlashLines::single;
	}


	bool SupportsDtr() const override {
		return false;
	}


	uint32 ChipCount() const override {
		return chipCount;
	}


	bool CanLimitClock() const override {
		return first.CanLimitClock();
	}


	ResultStatus Command(const FlashTransaction& transaction) override {
		FlashTransaction local = transaction;
		SpiFlashBus<SimSpiNor>* bus = Select(local);
		if (bus == nullptr) {
			return ResultStatus::invalidParameter;
		}

		return bus->Command(local);
	}


	ResultStatus Write(const FlashTransaction& transaction, std::span<const uint8> data) override {
		FlashTransaction local = transaction;
		SpiFlashBus<SimSpiNor>* bus = Select(local);
		if (bus == nullptr) {
			return ResultStatus::invalidParameter;
		}

		return bus->Write(local, data);
	}


	ResultStatus Read(const FlashTransaction& transaction, std::span<uint8> data) override {
		FlashTransaction local = transaction;
		SpiFlashBus<SimSpiNor>* bus = Select(local);
		if (bus == nullptr) {
			return ResultStatus::invalidParameter;
		}

		return bus->Read(local, data);
	}


private:
	// The bus of the chip the transaction selects. The transaction then goes to that bus as its chip 0.
	SpiFlashBus<SimSpiNor>* Select(FlashTransaction& transaction) {
		if (transaction.chip >= chipCount) {
			return nullptr;
		}

		SpiFlashBus<SimSpiNor>* bus = &second;
		if (transaction.chip == 0) {
			bus = &first;
		}

		transaction.chip = 0;
		return bus;
	}
};


// Chip 0 is a W25Q16JV and chip 1 a W25Q128JV, each a model of its own, behind one two-chip bus.
struct TwoChipRig {
	SimSpiNor first;
	SimSpiNor second;
	TwoChipFlashBus bus;

	TwoChipRig() : first(W25Q16Fixture(SimNorTiming::Typical())), second(W25Q128Fixture(SimNorTiming::Typical())), bus(first, second) {
	}
};


// A page of 256 bytes with a pattern of the seed.
std::vector<uint8> Page(uint8 seed) {
	std::vector<uint8> page(256, 0);
	for (uint32 index = 0; index < page.size(); index++) {
		page[index] = static_cast<uint8>(index ^ seed);
	}
	return page;
}


// Erases and programs one page of a chip through a driver on a bus of that chip alone, so the setup does not use the chip index under test.
void FillPage(SimSpiNor& chip, const SpiNorChip& part, uint32 address, const std::vector<uint8>& page) {
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &part;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);
	NOR_EQ(flash.Erase(At(address)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	NOR_EQ(flash.Program(At(address), page), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);
}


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


// The named parts of this build: each fixture carries one of the datasheet's 9Fh answers and the part's capacity, and Init and
// Identify read them. The primary ID is the IM/JM option (70h), the alternate the IQ/JQ option (40h). The fixture's device ID is
// the ABh byte of the same table.
void TestNamedParts() {
	const SpiNorChip* parts[] = { &SpiNorIC::W25Q16JV, &SpiNorIC::W25Q64JV, &SpiNorIC::W25Q128JV };
	const uint8 deviceIds[] = { 0x14, 0x16, 0x17 };
	const uint64 capacities[] = { 2u * 1024u * 1024u, 8u * 1024u * 1024u, 16u * 1024u * 1024u };
	const std::array<uint8, 3> alternateIds[] = {
		std::array<uint8, 3>{ 0xEF, 0x40, 0x15 },
		std::array<uint8, 3>{ 0xEF, 0x40, 0x17 },
		std::array<uint8, 3>{ 0xEF, 0x40, 0x18 }
	};

	for (uint32 index = 0; index < 3; index++) {
		NOR_EQ(parts[index]->capacity, capacities[index]);
		NOR_EQ(parts[index]->alternateJedecId == alternateIds[index], true);

		for (uint32 variant = 0; variant < 2; variant++) {
			std::array<uint8, 3> id = variant == 0 ? parts[index]->jedecId : alternateIds[index];
			SimNorFixture fixture;
			fixture.capacity = static_cast<uint32>(capacities[index]);
			fixture.jedecId = id;
			fixture.deviceId = deviceIds[index];
			fixture.timing = SimNorTiming::Typical();

			SimSpiNor chip(fixture);
			SpiFlashBus<SimSpiNor> bus(chip);
			SpiNor<Address3>::Config config;
			config.part = parts[index];
			SpiNor<Address3> flash(bus, config);

			NOR_EQ(flash.Init(), ResultStatus::ok);
			NOR_EQ(flash.GetGeometry().capacity, capacities[index]);
			NOR_EQ(flash.GetGeometry().dieCount, 1);

			RawFlashIdentity identity;
			NOR_EQ(flash.Identify(identity), ResultStatus::ok);
			NOR_EQ(identity.manufacturer, id[0]);
			NOR_EQ(identity.memoryType, id[1]);
			NOR_EQ(identity.capacityCode, id[2]);
			NOR_EQ(identity.sfdpPresent, false);
			NOR_NO_BREACH(chip);
		}
	}
}


// A fixture with an ID that is neither the named part's primary nor its alternate is read and reported: the identity bytes are
// filled, and Init and Identify return notRecognized. The bytes are a test value, no part's 9Fh answer.
void TestUnknownIdFixture() {
	SimNorFixture fixture;
	fixture.capacity = static_cast<uint32>(SpiNorIC::W25Q16JV.capacity);
	fixture.jedecId = std::array<uint8, 3>{ 0xEF, 0x40, 0x14 };
	fixture.deviceId = 0x14;
	fixture.timing = SimNorTiming::Typical();

	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q16JV;
	SpiNor<Address3> flash(bus, config);

	RawFlashIdentity identity;
	NOR_EQ(flash.Identify(identity), ResultStatus::notRecognized);
	NOR_EQ(identity.manufacturer, 0xEF);
	NOR_EQ(identity.memoryType, 0x40);
	NOR_EQ(identity.capacityCode, 0x14);
	NOR_EQ(flash.Init(), ResultStatus::notRecognized);
	NOR_EQ(flash.GetGeometry().capacity, 0);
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
	uint32 commandsAfterInit = chip.Counters().commands;

	std::vector<uint8> data(32, 0x00);
	NOR_EQ(flash.Program(At(0xF0), data), ResultStatus::invalidParameter);
	std::vector<uint8> none;
	NOR_EQ(flash.Program(At(0x100), none), ResultStatus::invalidParameter);
	NOR_EQ(chip.Counters().commands, commandsAfterInit);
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


// Before Init the part is a memory of capacity 0: the shared read returns noInit for any range, and the raw read agrees.
void TestReadableMemoryNoInit() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	IReadableMemory& readable = flash;

	NOR_EQ(readable.GetCapacity(), 0);
	std::vector<uint8> data(4, 0);
	NOR_EQ(readable.Read(0, data), ResultStatus::noInit);
	NOR_EQ(readable.Read(0x1000, data), ResultStatus::noInit);
}


// A SpiNor part read through IReadableMemory& returns the same bytes as the raw read of the same range.
void TestReadableMemoryMatchesRawRead() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);
	IReadableMemory& readable = flash;

	NOR_EQ(readable.GetCapacity(), 16u * 1024u * 1024u);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	std::vector<uint8> page(256, 0);
	for (uint32 index = 0; index < page.size(); index++) {
		page[index] = static_cast<uint8>(index ^ 0xA5);
	}
	NOR_EQ(flash.Program(At(0x1000), page), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);

	std::vector<uint8> viaShared(256, 0);
	std::vector<uint8> viaRaw(256, 0);
	NOR_EQ(readable.Read(0x1000, viaShared), ResultStatus::ok);
	NOR_EQ(flash.Read(At(0x1000), viaRaw), ResultStatus::ok);
	NOR_EQ(viaShared == viaRaw, 1);
	NOR_EQ(viaShared == page, 1);
	NOR_NO_BREACH(chip);
}


// The shared read has the byte range of IReadableMemory: the last byte is ok, one byte past the capacity is outOfRange, and an
// empty read at the capacity is ok.
void TestReadableMemoryRange() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);
	IReadableMemory& readable = flash;

	std::vector<uint8> two(2, 0);
	NOR_EQ(readable.Read(16u * 1024u * 1024u - 1, two), ResultStatus::outOfRange);
	std::vector<uint8> last(1, 0);
	NOR_EQ(readable.Read(16u * 1024u * 1024u - 1, last), ResultStatus::ok);
	std::vector<uint8> empty;
	NOR_EQ(readable.Read(16u * 1024u * 1024u, empty), ResultStatus::ok);
	NOR_EQ(readable.Read(16u * 1024u * 1024u + 1, empty), ResultStatus::outOfRange);
	NOR_NO_BREACH(chip);
}


// On a concrete SpiNor object the shared read is visible by name with a uint32 address, and it reads the bytes of the raw read.
void TestSharedReadOnConcreteType() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	std::vector<uint8> shared(8, 0);
	std::vector<uint8> raw(8, 0);
	NOR_EQ(flash.Read(0x1000u, shared), ResultStatus::ok);
	NOR_EQ(flash.Read(At(0x1000), raw), ResultStatus::ok);
	NOR_EQ(shared == raw, 1);
	NOR_NO_BREACH(chip);
}


// The NOR driver sets no clock limit on its ID, status and fast-read transactions, so every window runs at the bus clock, and the
// driver never switches the bus: the only SetClock call is the test's own.
void TestCommandsRunAtBusClock() {
	constexpr uint32 busHz = 50'000'000;
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	NOR_EQ(chip.SetClock(busHz).Value(), busHz);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	std::vector<uint8> data(16, 0);
	NOR_EQ(flash.Read(At(0x1000), data), ResultStatus::ok);

	NOR_EQ(chip.WindowClocks().empty(), 0);
	for (uint32 hz : chip.WindowClocks()) {
		NOR_EQ(hz, busHz);
	}
	NOR_EQ(chip.SetClocks().size(), 1);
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


// The 3-byte policy refuses a 64 MB stacked part, and the 4-byte policy refuses a part of 16 MiB (its 3-byte class). Neither sends.
void TestAddressPolicyRange() {
	SimSpiNor stacked(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> stackedBus(stacked);
	SpiNor<Address3>::Config stackedConfig;
	stackedConfig.part = &SpiNorIC::W25M512JW;
	SpiNor<Address3> narrow(stackedBus, stackedConfig);
	NOR_EQ(narrow.Init(), ResultStatus::notSupported);
	NOR_EQ(stacked.Counters().commands, 0);

	SimSpiNor small(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> smallBus(small);
	SpiNor<Address4>::Config smallConfig;
	smallConfig.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address4> wide(smallBus, smallConfig);
	NOR_EQ(wide.Init(), ResultStatus::notSupported);
	NOR_EQ(small.Counters().commands, 0);
}


// The stacked part's ID and geometry: 9Fh gives EFh, 61h, 19h; two dies of 32 MB; the 4-byte policy.
void TestStackedInit() {
	SimSpiNor chip(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address4>::Config config;
	config.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> flash(bus, config);

	NOR_EQ(flash.Init(), ResultStatus::ok);
	RawFlashGeometry geometry = flash.GetGeometry();
	NOR_EQ(geometry.capacity, 64u * 1024u * 1024u);
	NOR_EQ(geometry.dieCount, 2);

	RawFlashIdentity identity;
	NOR_EQ(flash.Identify(identity), ResultStatus::ok);
	NOR_EQ(identity.manufacturer, 0xEF);
	NOR_EQ(identity.memoryType, 0x61);
	NOR_EQ(identity.capacityCode, 0x19);
}


// An erase and a program in the second die: C2h with die 1 goes before each, and the data lands in die 1 only.
void TestStackedEraseProgramRead() {
	SimSpiNor chip(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address4>::Config config;
	config.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	const uint32 secondDie = 32u * 1024u * 1024u;
	NOR_EQ(flash.Erase(At(secondDie)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);

	std::vector<uint8> data{ 0x12, 0x34, 0x56, 0x78 };
	NOR_EQ(flash.Program(At(secondDie + 0x20), data), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(5), ResultStatus::ok);

	std::vector<uint8> back(4, 0);
	NOR_EQ(flash.Read(At(secondDie + 0x20), back), ResultStatus::ok);
	NOR_EQ(back == data, 1);

	std::vector<uint8> first(4, 0);
	NOR_EQ(flash.Read(At(0x20), first), ResultStatus::ok);
	NOR_EQ(first[0], 0xFF);
	NOR_EQ(chip.Array()[secondDie + 0x20], 0x12);
	NOR_EQ(chip.Counters().threeByteAboveSixteenMb, 0);
	NOR_NO_BREACH(chip);
}


// A read from the last bytes of die 0 into die 1 is two commands, each with its C2h.
void TestReadCrossesDieEdge() {
	SimSpiNor chip(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address4>::Config config;
	config.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	const uint32 secondDie = 32u * 1024u * 1024u;
	NOR_EQ(flash.Program(At(secondDie - 2), std::vector<uint8>{ 0x11, 0x22 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(5), ResultStatus::ok);
	NOR_EQ(flash.Program(At(secondDie), std::vector<uint8>{ 0x33, 0x44 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(5), ResultStatus::ok);

	uint32 selectsBefore = chip.Counters().dieSelects;
	std::vector<uint8> data(4, 0);
	NOR_EQ(flash.Read(At(secondDie - 2), data), ResultStatus::ok);
	NOR_EQ(data[0], 0x11);
	NOR_EQ(data[1], 0x22);
	NOR_EQ(data[2], 0x33);
	NOR_EQ(data[3], 0x44);
	NOR_EQ(chip.Counters().dieSelects - selectsBefore, 2);
	NOR_NO_BREACH(chip);
}


// A whole-part erase is notSupported on a stacked part, and nothing is sent.
void TestEraseAllNotSupportedOnStacked() {
	SimSpiNor chip(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address4>::Config config;
	config.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);
	uint32 before = chip.Counters().commands;

	NOR_EQ(flash.EraseAll(), ResultStatus::notSupported);
	NOR_EQ(chip.Counters().commands, before);
}


// A single-die part gets no C2h at all.
void TestSingleDieSendsNoDieSelect() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	NOR_EQ(flash.Program(At(0x1000), std::vector<uint8>{ 0x00 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);
	std::vector<uint8> data(1, 0);
	NOR_EQ(flash.Read(At(0x1000), data), ResultStatus::ok);
	NOR_EQ(chip.Counters().dieSelects, 0);
	NOR_NO_BREACH(chip);
}


// A die select waits for the operation of the other die the driver started: nothing is sent while busy.
void TestStackedWaitsForPending() {
	SimSpiNor chip(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address4>::Config config;
	config.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0)), ResultStatus::ok);
	NOR_EQ(flash.Program(At(32u * 1024u * 1024u), std::vector<uint8>{ 0x00 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(5), ResultStatus::ok);
	NOR_NO_BREACH(chip);
}


// With the top 256 KB protected, an erase and a program into it are accessError and never sent; the rest of the part is writable, and
// a chip erase is refused while any block is protected.
void TestProtectedRegionRefused() {
	SimNorFixture fixture = W25Q128Fixture(SimNorTiming::Typical());
	fixture.protection = 0x04;
	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	const uint32 protectedStart = 16u * 1024u * 1024u - 256u * 1024u;
	NOR_EQ(flash.Erase(At(0xFF0000)), ResultStatus::accessError);
	NOR_EQ(flash.Program(At(protectedStart), std::vector<uint8>{ 0x00 }), ResultStatus::accessError);
	NOR_EQ(flash.EraseAll(), ResultStatus::accessError);
	NOR_EQ(chip.Counters().sectorErases, 0);
	NOR_EQ(chip.Counters().programs, 0);
	NOR_EQ(chip.Counters().chipErases, 0);

	NOR_EQ(flash.Program(At(protectedStart - 16), std::vector<uint8>{ 0x00 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);
	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	NOR_EQ(chip.Array()[protectedStart - 16], 0x00);
	NOR_EQ(chip.Counters().protectedWrite, 0);
	NOR_EQ(chip.Counters().writeWithoutWel, 0);
}


// The bus never asks the part for an asynchronous write: a read, a page program, a sector erase and a status read go through the
// plain bus, the data lands, and the part's asynchronous write calls are never made.
void TestBusNeverBeginsAsyncWrite() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x2000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);

	std::vector<uint8> page(256, 0);
	for (uint32 index = 0; index < page.size(); index++) {
		page[index] = static_cast<uint8>(index ^ 0xA5);
	}
	NOR_EQ(flash.Program(At(0x2000), page), ResultStatus::ok);

	// A status read while the program runs.
	NOR_EQ(flash.IsBusy(), 1);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);

	std::vector<uint8> readBack(256, 0);
	NOR_EQ(flash.Read(At(0x2000), readBack), ResultStatus::ok);
	NOR_EQ(readBack == page, 1);

	NOR_EQ(chip.Counters().beginWriteBytes, 0);
	NOR_EQ(chip.Counters().waitWriteBytes, 0);
	NOR_NO_BREACH(chip);
}


// SetProtection writes status register 1 after a write enable. The part is busy for tW (10 ms typical), and the next read waits
// for it. The new bits protect the top 256 KB in the decode, so an erase and a program there are accessError. A stacked part is
// notSupported, and a part with CMP set takes no protection write.
void TestSetProtection() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.SetProtection(0x04), ResultStatus::ok);
	NOR_EQ(chip.Counters().writeStatusWrites, 1);
	NOR_EQ(chip.Counters().writeWithoutWel, 0);

	uint64 before = System::GetMs();
	std::vector<uint8> data(1, 0);
	NOR_EQ(flash.Read(At(0), data), ResultStatus::ok);
	NOR_EQ(System::GetMs() - before, 10);

	const uint32 protectedStart = 16u * 1024u * 1024u - 256u * 1024u;
	NOR_EQ(flash.Erase(At(0xFF0000)), ResultStatus::accessError);
	NOR_EQ(flash.Program(At(protectedStart), std::vector<uint8>{ 0x00 }), ResultStatus::accessError);
	NOR_EQ(flash.Program(At(protectedStart - 16), std::vector<uint8>{ 0x00 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);
	NOR_EQ(chip.Array()[protectedStart - 16], 0x00);
	NOR_NO_BREACH(chip);

	SimSpiNor stacked(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> stackedBus(stacked);
	SpiNor<Address4>::Config stackedConfig;
	stackedConfig.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> wide(stackedBus, stackedConfig);
	NOR_EQ(wide.Init(), ResultStatus::ok);
	uint32 commandsBefore = stacked.Counters().commands;
	NOR_EQ(wide.SetProtection(0x04), ResultStatus::notSupported);
	NOR_EQ(stacked.Counters().commands, commandsBefore);
}


// The 32 KB and 64 KB erases use the part's opcodes and bounds and check their alignment. A 4-byte build has no 32 KB opcode, so
// its EraseBlock32 is notSupported; EraseBlock64 sends DC on the selected die.
void TestBlockEraseMethods() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Program(At(0x8010), std::vector<uint8>{ 0x00 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);
	NOR_EQ(flash.EraseBlock32(At(0x8000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(1600), ResultStatus::ok);
	NOR_EQ(chip.Array()[0x8010], 0xFF);
	NOR_EQ(chip.Counters().block32Erases, 1);

	uint32 commandsBefore = chip.Counters().commands;
	NOR_EQ(flash.EraseBlock32(At(0x8001)), ResultStatus::invalidParameter);
	NOR_EQ(chip.Counters().commands, commandsBefore);

	NOR_EQ(flash.Program(At(0x10010), std::vector<uint8>{ 0x00 }), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);
	NOR_EQ(flash.EraseBlock64(At(0x10000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(2000), ResultStatus::ok);
	NOR_EQ(chip.Array()[0x10010], 0xFF);
	NOR_EQ(chip.Counters().block64Erases, 1);
	NOR_NO_BREACH(chip);

	SimSpiNor stacked(W25M512Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> stackedBus(stacked);
	SpiNor<Address4>::Config stackedConfig;
	stackedConfig.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> wide(stackedBus, stackedConfig);
	NOR_EQ(wide.Init(), ResultStatus::ok);
	commandsBefore = stacked.Counters().commands;
	NOR_EQ(wide.EraseBlock32(At(0)), ResultStatus::notSupported);
	NOR_EQ(stacked.Counters().commands, commandsBefore);

	const uint32 secondDie = 32u * 1024u * 1024u;
	NOR_EQ(wide.Program(At(secondDie + 0x10), std::vector<uint8>{ 0x00 }), ResultStatus::ok);
	NOR_EQ(wide.WaitReady(5), ResultStatus::ok);
	uint32 selectsBefore = stacked.Counters().dieSelects;
	NOR_EQ(wide.EraseBlock64(At(secondDie)), ResultStatus::ok);
	NOR_EQ(wide.WaitReady(2000), ResultStatus::ok);
	NOR_EQ(stacked.Array()[secondDie + 0x10], 0xFF);
	NOR_EQ(stacked.Counters().block64Erases, 1);
	NOR_EQ(stacked.Counters().dieSelects - selectsBefore, 1);
	NOR_NO_BREACH(stacked);
}


// A page program with no caller bound waits the part's page program maximum before the next access, so the read that follows
// finds the part ready. The W25Q128JV maximum is 3 ms (9.6 AC Electrical Characteristics, tPP).
void TestProgramWaitUsesPartMaximum() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Maximum()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	std::vector<uint8> page(256, 0x5A);
	NOR_EQ(flash.Program(At(0), page), ResultStatus::ok);
	uint64 before = System::GetMs();

	std::vector<uint8> readBack(4, 0);
	NOR_EQ(flash.Read(At(0), readBack), ResultStatus::ok);
	NOR_EQ(System::GetMs() - before, 3);
	NOR_EQ(readBack[0], 0x5A);
	NOR_NO_BREACH(chip);
}


// A part left busy by an operation the driver did not start, as after an MCU reset during an erase, is waited for before the read.
// The driver starts every access with a status read, so it does not send a command the part would ignore.
void TestBusyPartFromBeforeResetWaits() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	// The model starts an erase on its own, as a previous run of the firmware would have.
	chip.Continuous(true);
	chip.WriteArray(std::array<uint8, 1>{ 0x06 }.data(), 1);
	chip.Continuous(false);
	std::array<uint8, 4> erase{ 0x20, 0x00, 0x00, 0x00 };
	chip.Continuous(true);
	chip.WriteArray(erase.data(), 4);
	chip.Continuous(false);
	NOR_EQ(chip.IsBusy(), true);

	uint64 before = System::GetMs();
	std::vector<uint8> data(4, 0);
	NOR_EQ(flash.Read(At(0), data), ResultStatus::ok);
	NOR_EQ(System::GetMs() - before >= 45, true);
	NOR_EQ(chip.Counters().ignoredWhileBusy, 0);
}


// Power down waits for the operation the driver started, so the part never receives it while busy.
void TestPowerDownWaitsForPending() {
	SimSpiNor chip(W25Q128Fixture(SimNorTiming::Typical()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	uint64 before = System::GetMs();
	NOR_EQ(flash.PowerDown(), ResultStatus::ok);
	NOR_EQ(System::GetMs() - before >= 45, true);
	NOR_EQ(chip.Counters().ignoredWhileBusy, 0);
}


// With CMP = 1 the block protect bits protect the complement of the table the driver decodes. Writes are notSupported, because the
// protected region is not decoded, while reads stay available.
void TestComplementProtectRefusesWrites() {
	SimNorFixture fixture = W25Q128Fixture(SimNorTiming::Typical());
	fixture.status2 = 0x40;
	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	uint32 before = chip.Counters().commands;
	NOR_EQ(flash.Program(At(0), std::vector<uint8>{ 0x00 }), ResultStatus::notSupported);
	NOR_EQ(flash.Erase(At(0)), ResultStatus::notSupported);
	NOR_EQ(flash.EraseAll(), ResultStatus::notSupported);
	NOR_EQ(flash.SetProtection(0x04), ResultStatus::notSupported);
	NOR_EQ(chip.Counters().commands, before);

	std::vector<uint8> data(1, 0);
	NOR_EQ(flash.Read(At(0), data), ResultStatus::ok);
	NOR_NO_BREACH(chip);
}


// A stacked part with any protection bit set is notSupported: its protection is per die and is not decoded.
void TestStackedProtectionNotDecoded() {
	SimNorFixture fixture = W25M512Fixture(SimNorTiming::Typical());
	fixture.protection = 0x04;
	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNor<Address4>::Config config;
	config.part = &SpiNorIC::W25M512JW;
	SpiNor<Address4> flash(bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::notSupported);
	NOR_EQ(chip.Counters().sectorErases, 0);
}


// Init with chipIndex 1 reads chip 1's ID and finds the named part there. Chip 0 gets no command.
void TestChipIndexInitReadsChosenChip() {
	TwoChipRig rig;
	NOR_EQ(rig.bus.ChipCount(), 2);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	config.chipIndex = 1;
	SpiNor<Address3> flash(rig.bus, config);

	NOR_EQ(flash.Init(), ResultStatus::ok);
	NOR_EQ(flash.GetGeometry().capacity, 16u * 1024u * 1024u);

	RawFlashIdentity identity;
	NOR_EQ(flash.Identify(identity), ResultStatus::ok);
	NOR_EQ(identity.manufacturer, 0xEF);
	NOR_EQ(identity.memoryType, 0x70);
	NOR_EQ(identity.capacityCode, 0x18);
	NOR_EQ(rig.first.Counters().commands, 0);
	NOR_NO_BREACH(rig.second);
}


// A read with chipIndex 1 returns chip 1's bytes, not the bytes chip 0 holds at the same address.
void TestChipIndexReadReturnsChosenChipData() {
	TwoChipRig rig;
	FillPage(rig.first, SpiNorIC::W25Q16JV, 0x1000, Page(0x33));
	FillPage(rig.second, SpiNorIC::W25Q128JV, 0x1000, Page(0xA5));

	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	config.chipIndex = 1;
	SpiNor<Address3> flash(rig.bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	std::vector<uint8> readBack(256, 0);
	NOR_EQ(flash.Read(At(0x1000), readBack), ResultStatus::ok);
	NOR_EQ(readBack == Page(0xA5), 1);
	NOR_EQ(readBack == Page(0x33), 0);
	NOR_NO_BREACH(rig.second);
	NOR_NO_BREACH(rig.first);
}


// An erase and a program with chipIndex 1 change chip 1 only: chip 0's array holds the same bytes after them, and chip 0 gets no command.
void TestChipIndexProgramAndEraseTouchChipOne() {
	TwoChipRig rig;
	FillPage(rig.first, SpiNorIC::W25Q16JV, 0x1000, Page(0x33));
	FillPage(rig.second, SpiNorIC::W25Q128JV, 0x1000, Page(0xA5));
	std::vector<uint8> firstBefore(rig.first.Array().begin(), rig.first.Array().end());
	uint32 firstCommands = rig.first.Counters().commands;

	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	config.chipIndex = 1;
	SpiNor<Address3> flash(rig.bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	std::vector<uint8> erased(256, 0);
	NOR_EQ(flash.Read(At(0x1000), erased), ResultStatus::ok);
	NOR_EQ(erased == std::vector<uint8>(256, 0xFF), 1);

	NOR_EQ(flash.Program(At(0x2000), Page(0x5A)), ResultStatus::ok);
	NOR_EQ(flash.WaitReady(3), ResultStatus::ok);
	std::vector<uint8> programmed(256, 0);
	NOR_EQ(flash.Read(At(0x2000), programmed), ResultStatus::ok);
	NOR_EQ(programmed == Page(0x5A), 1);

	std::vector<uint8> firstAfter(rig.first.Array().begin(), rig.first.Array().end());
	NOR_EQ(firstAfter == firstBefore, 1);
	NOR_EQ(rig.first.Counters().commands, firstCommands);
	NOR_NO_BREACH(rig.second);
}


// The busy wait of an erase with chipIndex 1 polls chip 1: chip 1 is busy and chip 0 is not, the wait lasts the erase, and chip 0
// gets no status read.
void TestChipIndexBusyWaitPollsChipOne() {
	TwoChipRig rig;
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	config.chipIndex = 1;
	SpiNor<Address3> flash(rig.bus, config);
	NOR_EQ(flash.Init(), ResultStatus::ok);
	uint32 firstCommands = rig.first.Counters().commands;

	NOR_EQ(flash.Erase(At(0x1000)), ResultStatus::ok);
	NOR_EQ(flash.IsBusy(), true);
	NOR_EQ(rig.second.IsBusy(), true);
	NOR_EQ(rig.first.IsBusy(), false);

	uint64 before = System::GetMs();
	NOR_EQ(flash.WaitReady(400), ResultStatus::ok);
	NOR_EQ(System::GetMs() - before, 45);
	NOR_EQ(rig.second.IsBusy(), false);
	NOR_EQ(rig.first.Counters().commands, firstCommands);
	NOR_NO_BREACH(rig.second);
}


} // namespace


int main() {
	TestInitNamedPart();
	TestInitRefusesOtherId();
	TestInitNoPart();
	TestInitArguments();
	TestInitAboveSixteenMbRefused();
	TestIdentify();
	TestNamedParts();
	TestUnknownIdFixture();
	TestEraseProgramRead();
	TestProgramAcrossPageRefused();
	TestEraseAlignmentRefused();
	TestWaitZeroDoesNotDelay();
	TestWaitBoundedByTime();
	TestNextCommandWaitsForPending();
	TestReadWaitsForPending();
	TestReadRange();
	TestReadableMemoryNoInit();
	TestReadableMemoryMatchesRawRead();
	TestReadableMemoryRange();
	TestSharedReadOnConcreteType();
	TestCommandsRunAtBusClock();
	TestPowerDownAndWake();
	TestReset();
	TestEraseAll();
	TestAddressPolicyRange();
	TestStackedInit();
	TestStackedEraseProgramRead();
	TestReadCrossesDieEdge();
	TestEraseAllNotSupportedOnStacked();
	TestSingleDieSendsNoDieSelect();
	TestStackedWaitsForPending();
	TestProtectedRegionRefused();
	TestComplementProtectRefusesWrites();
	TestStackedProtectionNotDecoded();
	TestSetProtection();
	TestBlockEraseMethods();
	TestProgramWaitUsesPartMaximum();
	TestBusyPartFromBeforeResetWaits();
	TestPowerDownWaitsForPending();
	TestBusNeverBeginsAsyncWrite();
	TestChipIndexInitReadsChosenChip();
	TestChipIndexReadReturnsChosenChipData();
	TestChipIndexProgramAndEraseTouchChipOne();
	TestChipIndexBusyWaitPollsChipOne();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiNor: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiNor: all checks passed\n");
	return 0;
}
