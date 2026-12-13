#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/IC/W25Q16JV.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/SpiNorBlockView.h>
#include "SimSpiNor.h"
#include <cstdio>
#include <vector>


// Host tests of the 32 KB and 64 KB erase view over the SPI NOR driver and the W25Q16JV model: the geometry, the aligned block erase
// that blanks exactly its block, the misaligned refusal with no command sent, the forwarded calls, and the part's own answers passed
// through. Every test asserts that the model counted no breach.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiNorBlockView.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiNorBlockView.cpp:%d: %s is false\n", line, expression);
	}
}


#define VIEW_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define VIEW_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


using Nor = SpiNor<Address3>;
using View64 = SpiNorBlockView<Nor, 65536U>;
using View32 = SpiNorBlockView<Nor, 32768U>;


constexpr uint32 pageBytes = 256U;
constexpr uint32 sectorBytes = 4096U;
constexpr uint32 blockBytes = 65536U;
constexpr uint32 halfBlockBytes = 32768U;
constexpr uint32 longTimeoutMs = 5000U;


// The W25Q16JV model (2 MiB) on the plain bus, with the driver on top. Start initialises the part at simulated time zero.
struct Rig {
	SimSpiNor chip;
	SpiFlashBus<SimSpiNor> bus;
	Nor flash;


	explicit Rig(SimNorTiming timing = SimNorTiming::Typical()) : chip(Fixture(timing)), bus(chip), flash(bus, PartConfig()) {
	}


	static SimNorFixture Fixture(SimNorTiming timing) {
		SimNorFixture fixture;
		fixture.capacity = static_cast<uint32>(SpiNorIC::W25Q16JV.capacity);
		fixture.jedecId = SpiNorIC::W25Q16JV.jedecId;
		fixture.deviceId = 0x14;
		fixture.timing = timing;
		return fixture;
	}


	static Nor::Config PartConfig() {
		Nor::Config config;
		config.part = &SpiNorIC::W25Q16JV;
		return config;
	}


	ResultStatus Start() {
		VhalSim::SetMs(0);
		return flash.Init();
	}


	// No breach of the chip rules, which the driver must never cause.
	bool Clean() const {
		const SimNorCounters& counters = chip.Counters();
		return counters.ignoredWhileBusy == 0 && counters.writeWithoutWel == 0 && counters.misalignedErase == 0 &&
			counters.incompleteCommand == 0 && counters.unknownCommands == 0;
	}
};


// The bytes of a range of the part through the view, read in one call.
std::vector<uint8> ReadThrough(IRawFlash& flash, uint32 address, uint32 length) {
	std::vector<uint8> bytes(length, 0);
	ResultStatus status = flash.Read(RawFlashAddress{ address, 0 }, std::span<uint8>(bytes));
	VIEW_EQ(status, ResultStatus::ok);
	return bytes;
}


// The number of bytes in bytes that are not value.
uint32 CountNot(const std::vector<uint8>& bytes, uint8 value) {
	uint32 count = 0;
	for (uint8 byte : bytes) {
		if (byte != value) {
			count++;
		}
	}

	return count;
}


// Programs length bytes of value from address, one page at a time. Every program must return ok.
void ProgramFill(IRawFlash& flash, uint32 address, uint32 length, uint8 value) {
	std::vector<uint8> page(pageBytes, value);
	for (uint32 offset = 0; offset < length; offset += pageBytes) {
		ResultStatus status = flash.Program(RawFlashAddress{ address + offset, 0 }, std::span<const uint8>(page));
		VIEW_EQ(status, ResultStatus::ok);
		VIEW_EQ(flash.WaitReady(longTimeoutMs), ResultStatus::ok);
	}
}


void TestGeometry() {
	Rig rig;
	View64 view64(rig.flash);
	View32 view32(rig.flash);

	RawFlashGeometry before = view64.GetGeometry();
	VIEW_EQ(before.capacity, 0);
	VIEW_EQ(before.eraseSize, blockBytes);

	VIEW_EQ(rig.Start(), ResultStatus::ok);

	RawFlashGeometry geometry64 = view64.GetGeometry();
	VIEW_EQ(geometry64.capacity, 2U * 1024U * 1024U);
	VIEW_EQ(geometry64.eraseSize, blockBytes);
	VIEW_EQ(geometry64.programSize, pageBytes);
	VIEW_EQ(geometry64.addressUnit, 1);
	VIEW_EQ(geometry64.rewrite, RewriteRule::clearBits);

	RawFlashGeometry geometry32 = view32.GetGeometry();
	VIEW_EQ(geometry32.eraseSize, halfBlockBytes);
	VIEW_EQ(geometry32.capacity, geometry64.capacity);

	// The part itself keeps its 4 KB sector.
	VIEW_EQ(rig.flash.GetGeometry().eraseSize, sectorBytes);
	VIEW_EQ(view64.GetCapacity(), 2U * 1024U * 1024U);

	RawFlashIdentity identity;
	VIEW_EQ(view64.Identify(identity), ResultStatus::ok);
	VIEW_EQ(identity.manufacturer, 0xEF);
	VIEW_TRUE(rig.Clean());
}


void TestBlock64EraseBlanksOnlyItsBlock() {
	Rig rig;
	VIEW_EQ(rig.Start(), ResultStatus::ok);
	View64 view(rig.flash);

	// Block 1 is 0x10000 to 0x1FFFF. The sectors on both sides of it are programmed too, so a wrong erase would show there.
	ProgramFill(view, 0xF000U, sectorBytes, 0x00);
	ProgramFill(view, blockBytes, blockBytes, 0x00);
	ProgramFill(view, 0x20000U, sectorBytes, 0x00);

	RawFlashAddress block{ blockBytes, 0 };
	VIEW_EQ(view.Erase(block), ResultStatus::ok);
	VIEW_EQ(view.WaitReady(longTimeoutMs), ResultStatus::ok);

	VIEW_EQ(CountNot(ReadThrough(view, blockBytes, blockBytes), 0xFF), 0);
	VIEW_EQ(CountNot(ReadThrough(view, 0xF000U, sectorBytes), 0x00), 0);
	VIEW_EQ(CountNot(ReadThrough(view, 0x20000U, sectorBytes), 0x00), 0);
	VIEW_TRUE(rig.Clean());
}


void TestBlock32EraseBlanksOnlyItsBlock() {
	Rig rig;
	VIEW_EQ(rig.Start(), ResultStatus::ok);
	View32 view(rig.flash);

	// The 32 KB block at 0x8000, with the sectors on both sides programmed.
	ProgramFill(view, 0x7000U, sectorBytes, 0x00);
	ProgramFill(view, halfBlockBytes, halfBlockBytes, 0x00);
	ProgramFill(view, 0x10000U, sectorBytes, 0x00);

	VIEW_EQ(view.Erase(RawFlashAddress{ halfBlockBytes, 0 }), ResultStatus::ok);
	VIEW_EQ(view.WaitReady(longTimeoutMs), ResultStatus::ok);

	VIEW_EQ(CountNot(ReadThrough(view, halfBlockBytes, halfBlockBytes), 0xFF), 0);
	VIEW_EQ(CountNot(ReadThrough(view, 0x7000U, sectorBytes), 0x00), 0);
	VIEW_EQ(CountNot(ReadThrough(view, 0x10000U, sectorBytes), 0x00), 0);
	VIEW_TRUE(rig.Clean());
}


void TestMisalignedErase() {
	Rig rig;
	VIEW_EQ(rig.Start(), ResultStatus::ok);
	View64 view64(rig.flash);
	View32 view32(rig.flash);

	uint32 commandsBefore = rig.chip.Counters().commands;

	// A 4 KB sector and a 32 KB half-block are not 64 KB aligned.
	VIEW_EQ(view64.Erase(RawFlashAddress{ sectorBytes, 0 }), ResultStatus::invalidParameter);
	VIEW_EQ(view64.Erase(RawFlashAddress{ halfBlockBytes, 0 }), ResultStatus::invalidParameter);
	VIEW_EQ(view64.Erase(RawFlashAddress{ blockBytes + 1U, 0 }), ResultStatus::invalidParameter);

	// A 4 KB sector is not 32 KB aligned.
	VIEW_EQ(view32.Erase(RawFlashAddress{ sectorBytes, 0 }), ResultStatus::invalidParameter);

	// The check comes before any command: nothing reached the part.
	VIEW_EQ(rig.chip.Counters().commands, commandsBefore);

	// The aligned address of the 32 KB view is accepted.
	VIEW_EQ(view32.Erase(RawFlashAddress{ halfBlockBytes, 0 }), ResultStatus::ok);
	VIEW_EQ(view32.WaitReady(longTimeoutMs), ResultStatus::ok);
	VIEW_TRUE(rig.Clean());
}


void TestForwardedProgramAndRead() {
	Rig rig;
	VIEW_EQ(rig.Start(), ResultStatus::ok);
	View64 view(rig.flash);

	std::vector<uint8> page(pageBytes, 0);
	for (uint32 index = 0; index < pageBytes; index++) {
		page[index] = static_cast<uint8>(index * 7U + 3U);
	}

	VIEW_EQ(view.Program(RawFlashAddress{ 0x30000U, 0 }, std::span<const uint8>(page)), ResultStatus::ok);
	VIEW_TRUE(view.IsBusy());
	VIEW_EQ(view.WaitReady(longTimeoutMs), ResultStatus::ok);
	VIEW_TRUE(!view.IsBusy());

	std::vector<uint8> readBack = ReadThrough(view, 0x30000U, pageBytes);
	VIEW_TRUE(readBack == page);

	// The shared read of IReadableMemory reaches the same bytes.
	std::vector<uint8> sharedRead(pageBytes, 0);
	VIEW_EQ(view.Read(0x30000U, std::span<uint8>(sharedRead)), ResultStatus::ok);
	VIEW_TRUE(sharedRead == page);

	VIEW_TRUE(rig.Clean());
}


void TestEraseAllForwarded() {
	// The chip erase takes the datasheet maximum of the W25Q16JV (25 s), so the simulated chip erase is that long too. The typical
	// figure of the model (40 s) is longer than the maximum, and the wait of the driver is bounded by the maximum.
	SimNorTiming timing = SimNorTiming::Typical();
	timing.chipEraseMs = SpiNorIC::W25Q16JV.chipEraseMaxMs;
	Rig rig(timing);
	VIEW_EQ(rig.Start(), ResultStatus::ok);
	View64 view(rig.flash);

	ProgramFill(view, 0x40000U, sectorBytes, 0x00);
	VIEW_EQ(view.EraseAll(), ResultStatus::ok);
	VIEW_TRUE(view.IsBusy());
	VIEW_EQ(view.WaitReady(SpiNorIC::W25Q16JV.chipEraseMaxMs), ResultStatus::ok);
	VIEW_EQ(CountNot(ReadThrough(view, 0x40000U, sectorBytes), 0xFF), 0);
	VIEW_TRUE(rig.Clean());
}


void TestPartAnswersPassThrough() {
	// Before Init the part answers noInit, and the view passes it on.
	Rig beforeInit;
	View64 uninitialized(beforeInit.flash);
	VIEW_EQ(uninitialized.Erase(RawFlashAddress{ blockBytes, 0 }), ResultStatus::noInit);

	// A block in the protected region of the block protect bits is refused by the part: BP2 to BP0 = 001 protects the top 256 KB
	// (0x1C0000 to 0x1FFFFF of the 2 MiB part). The view reports the part's accessError, and no erase reaches the chip.
	Rig rig;
	VIEW_EQ(rig.Start(), ResultStatus::ok);
	VIEW_EQ(rig.flash.SetProtection(0x04), ResultStatus::ok);
	VIEW_EQ(rig.flash.WaitReady(longTimeoutMs), ResultStatus::ok);

	View64 view64(rig.flash);
	View32 view32(rig.flash);
	uint32 erasesBefore = rig.chip.Counters().block64Erases;
	VIEW_EQ(view64.Erase(RawFlashAddress{ 0x1C0000U, 0 }), ResultStatus::accessError);
	VIEW_EQ(view32.Erase(RawFlashAddress{ 0x1F8000U, 0 }), ResultStatus::accessError);
	VIEW_EQ(rig.chip.Counters().block64Erases, erasesBefore);

	// An unprotected block of the same view is erased.
	VIEW_EQ(view64.Erase(RawFlashAddress{ 0x10000U, 0 }), ResultStatus::ok);
	VIEW_EQ(view64.WaitReady(longTimeoutMs), ResultStatus::ok);
	VIEW_TRUE(rig.Clean());
}


}


int main() {
	TestGeometry();
	TestBlock64EraseBlanksOnlyItsBlock();
	TestBlock32EraseBlanksOnlyItsBlock();
	TestMisalignedErase();
	TestForwardedProgramAndRead();
	TestEraseAllForwarded();
	TestPartAnswersPassThrough();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiNorBlockView: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiNorBlockView: all checks passed\n");
	return 0;
}
