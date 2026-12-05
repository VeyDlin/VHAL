#include "SimSpiPsram.h"
#include <cstdio>
#include <vector>


// Host tests of the PSRAM chip model that the driver tests run against. The model is checked here on the bytes of the chip-select
// windows, rule by rule: tCEM, the linear and wrap-32 bursts, the page edge, the reset pair and the ID read. Each rule has a test
// that breaks it when the model is wrong.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSimSpiPsram.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define SIM_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


SimPsramFixture Fixture(uint32 clockHz, uint32 ceMaxUs) {
	SimPsramFixture fixture;
	fixture.clockHz = clockHz;
	fixture.ceMaxUs = ceMaxUs;
	return fixture;
}


// Advances the simulated clock past the 150 us power-up time, so the first command is accepted.
void PowerUp() {
	VhalSim::AdvanceMs(1);
}


void Window(SimSpiPsram& chip, const std::vector<uint8>& bytes) {
	chip.Continuous(true);
	chip.WriteArray(bytes.data(), static_cast<uint32>(bytes.size()));
	chip.Continuous(false);
}


std::vector<uint8> ReadWindow(SimSpiPsram& chip, const std::vector<uint8>& command, uint32 count) {
	std::vector<uint8> data(count, 0);
	chip.Continuous(true);
	chip.WriteArray(command.data(), static_cast<uint32>(command.size()));
	chip.ReadArray(data.data(), count);
	chip.Continuous(false);
	return data;
}


std::vector<uint8> Address(uint32 address) {
	return std::vector<uint8>{
		static_cast<uint8>(address >> 16),
		static_cast<uint8>(address >> 8),
		static_cast<uint8>(address)
	};
}


std::vector<uint8> Concat(std::vector<uint8> head, const std::vector<uint8>& tail) {
	head.insert(head.end(), tail.begin(), tail.end());
	return head;
}


void ResetChip(SimSpiPsram& chip) {
	Window(chip, std::vector<uint8>{ 0x66 });
	Window(chip, std::vector<uint8>{ 0x99 });
}


std::vector<uint8> ReadIdBytes(SimSpiPsram& chip, uint32 count) {
	return ReadWindow(chip, Concat(std::vector<uint8>{ 0x9F }, Address(0)), count);
}


std::vector<uint8> ReadId(SimSpiPsram& chip) {
	return ReadIdBytes(chip, 8);
}


// A command before the power-up time is counted, and one after it is not.
void TestPowerUp() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	Window(chip, std::vector<uint8>{ 0x66 });
	SIM_EQ(chip.Counters().commandBeforePowerUp, 1);

	PowerUp();
	Window(chip, std::vector<uint8>{ 0x66 });
	SIM_EQ(chip.Counters().commandBeforePowerUp, 1);
}


// The ID is eight bytes, and it is refused before a completed reset.
void TestReadId() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();

	std::vector<uint8> before = ReadId(chip);
	SIM_EQ(chip.Counters().idWithoutReset, 1);
	for (std::size_t index = 0; index < before.size(); index++) {
		SIM_EQ(before[index], 0xFF);
	}

	ResetChip(chip);
	std::vector<uint8> id = ReadId(chip);
	SIM_EQ(id[0], 0x0D);
	SIM_EQ(id[1], 0x5D);
	SIM_EQ(id[2], 0x52);
	SIM_EQ(id[7], 0xBB);
	SIM_EQ(chip.Counters().idReads, 1);
	SIM_EQ(chip.Counters().resets, 1);
}


// The ID read above 33 MHz is counted and refused.
void TestReadIdAboveLimit() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(50'000'000, 8));
	PowerUp();
	ResetChip(chip);

	std::vector<uint8> id = ReadId(chip);
	SIM_EQ(chip.Counters().idAboveLimit, 1);
	SIM_EQ(id[0], 0xFF);
}


// A write and a read burst linearly across a page edge below 84 MHz. The crossing is counted and accepted.
void TestLinearBurst() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();

	std::vector<uint8> pattern{ 0x11, 0x22, 0x33, 0x44 };
	Window(chip, Concat(Concat(std::vector<uint8>{ 0x02 }, Address(0x3FE)), pattern));
	std::vector<uint8> read = ReadWindow(chip, Concat(Concat(std::vector<uint8>{ 0x0B }, Address(0x3FE)), std::vector<uint8>{ 0xFF }), 4);

	for (std::size_t index = 0; index < pattern.size(); index++) {
		SIM_EQ(read[index], pattern[index]);
	}
	SIM_EQ(chip.Counters().writes, 1);
	SIM_EQ(chip.Counters().reads, 1);
	SIM_EQ(chip.Counters().pageCrossings, 2);
	SIM_EQ(chip.Counters().pageCrossAbove84, 0);
}


// A crossing above 84 MHz is counted as a breach, and the write has no effect.
void TestPageCrossAbove84() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(100'000'000, 8));
	PowerUp();

	std::vector<uint8> pattern{ 0x11, 0x22, 0x33, 0x44 };
	Window(chip, Concat(Concat(std::vector<uint8>{ 0x02 }, Address(0x3FE)), pattern));
	SIM_EQ(chip.Counters().pageCrossAbove84, 1);
	SIM_EQ(chip.Counters().writes, 0);
	SIM_EQ(chip.Array()[0x3FE], 0xFF);
}


// The wrap toggle makes a burst wrap within its 32-byte block, and a second toggle returns to linear.
void TestWrap32() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();

	Window(chip, std::vector<uint8>{ 0xC0 });
	SIM_EQ(chip.Counters().wrapToggles, 1);

	std::vector<uint8> pattern{ 0x11, 0x22, 0x33, 0x44 };
	Window(chip, Concat(Concat(std::vector<uint8>{ 0x02 }, Address(0x3FE)), pattern));
	std::vector<uint8> wrapped = ReadWindow(chip, Concat(Concat(std::vector<uint8>{ 0x0B }, Address(0x3FE)), std::vector<uint8>{ 0xFF }), 4);
	SIM_EQ(wrapped[0], 0x11);
	SIM_EQ(wrapped[1], 0x22);
	SIM_EQ(chip.Array()[0x3E0], 0x33);
	SIM_EQ(chip.Array()[0x3E1], 0x44);
	SIM_EQ(chip.Counters().pageCrossings, 0);

	Window(chip, std::vector<uint8>{ 0xC0 });
	Window(chip, Concat(Concat(std::vector<uint8>{ 0x02 }, Address(0x3FE)), pattern));
	SIM_EQ(chip.Array()[0x400], 0x33);
	SIM_EQ(chip.Array()[0x401], 0x44);
}


// The reset pair is 66h then 99h. Any other command between them cancels the reset.
void TestResetPair() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();

	Window(chip, std::vector<uint8>{ 0x66 });
	Window(chip, Concat(std::vector<uint8>{ 0x03 }, Address(0)));
	SIM_EQ(chip.Counters().resetCancels, 1);
	SIM_EQ(chip.Counters().resets, 0);

	ResetChip(chip);
	SIM_EQ(chip.Counters().resets, 1);
}


// A 99h without a 66h does not reset.
void TestResetWithoutEnable() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();
	Window(chip, std::vector<uint8>{ 0x99 });
	SIM_EQ(chip.Counters().resetWithoutEnable, 1);
	SIM_EQ(chip.Counters().resets, 0);
}


// At 25 MHz and tCEM 3 us the data window is eight bytes. Nine bytes are refused and leave the array unchanged.
void TestCeBoundary() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 3));
	PowerUp();

	std::vector<uint8> accepted{ 0x02, 0x00, 0x00, 0x10, 0xA1, 0xA2, 0xA3, 0xA4 };
	Window(chip, accepted);
	SIM_EQ(chip.Counters().writes, 1);
	SIM_EQ(chip.Array()[0x10], 0xA1);

	std::vector<uint8> refused{ 0x02, 0x00, 0x00, 0x20, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5 };
	Window(chip, refused);
	SIM_EQ(chip.Counters().ceLowTooLong, 1);
	SIM_EQ(chip.Counters().writes, 1);
	SIM_EQ(chip.Array()[0x20], 0xFF);
}


// The 12-byte ID window fits the exact tCEM at 33 MHz and 3 us, while a 12-byte data window does not.
void TestIdWindowFitsAt33() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(33'000'000, 3));
	PowerUp();
	ResetChip(chip);

	std::vector<uint8> id = ReadId(chip);
	SIM_EQ(chip.Counters().ceLowTooLong, 0);
	SIM_EQ(chip.Counters().idReads, 1);
	SIM_EQ(id[0], 0x0D);

	std::vector<uint8> refused{ 0x02, 0x00, 0x00, 0x10, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08 };
	Window(chip, refused);
	SIM_EQ(chip.Counters().ceLowTooLong, 1);
}


// At 25 MHz and tCEM 3 us even the 12-byte ID window is too long.
void TestIdWindowTooLongAt25() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 3));
	PowerUp();
	ResetChip(chip);

	ReadId(chip);
	SIM_EQ(chip.Counters().ceLowTooLong, 1);
}


// The short ID read of the Init check is three data bytes, a seven-byte window. It fits 3 us at 25 MHz.
void TestShortIdWindowAt25() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 3));
	PowerUp();
	ResetChip(chip);

	std::vector<uint8> id = ReadIdBytes(chip, 3);
	SIM_EQ(id[0], 0x0D);
	SIM_EQ(id[2], 0x52);
	SIM_EQ(chip.Counters().ceLowTooLong, 0);
	SIM_EQ(chip.Counters().idReads, 1);
}


// The short ID window needs about 18.8 MHz at 3 us: 19 MHz is accepted and 18.7 MHz, just below the exact bound, is refused.
void TestShortIdWindowBoundary() {
	VhalSim::SetMs(0);
	SimSpiPsram above(Fixture(19'000'000, 3));
	PowerUp();
	ResetChip(above);
	ReadIdBytes(above, 3);
	SIM_EQ(above.Counters().ceLowTooLong, 0);
	SIM_EQ(above.Counters().idReads, 1);

	VhalSim::SetMs(0);
	SimSpiPsram below(Fixture(18'700'000, 3));
	PowerUp();
	ResetChip(below);
	ReadIdBytes(below, 3);
	SIM_EQ(below.Counters().ceLowTooLong, 1);
}


// An address at or above the capacity is counted and refused.
void TestAddressBeyondCapacity() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();

	Window(chip, std::vector<uint8>{ 0x02, 0x80, 0x00, 0x00, 0x55 });
	SIM_EQ(chip.Counters().addressBeyondCapacity, 1);
}


// A window that ends before its three address bytes are complete is counted.
void TestIncompleteCommand() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();
	Window(chip, std::vector<uint8>{ 0x02, 0x00, 0x00 });
	SIM_EQ(chip.Counters().incompleteCommand, 1);
}


// The quad commands and the wrap toggle are counted; the driver never sends them.
void TestQuadAndUnknown() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();

	Window(chip, std::vector<uint8>{ 0x35 });
	Window(chip, std::vector<uint8>{ 0xEB });
	Window(chip, std::vector<uint8>{ 0x38 });
	Window(chip, std::vector<uint8>{ 0xF5 });
	Window(chip, std::vector<uint8>{ 0x00 });
	SIM_EQ(chip.Counters().quadCommands, 4);
	SIM_EQ(chip.Counters().unknownCommands, 1);
}


// 03h reads at 33 MHz or less and is refused above it.
void TestSlowRead() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	PowerUp();
	std::vector<uint8> data = ReadWindow(chip, Concat(std::vector<uint8>{ 0x03 }, Address(0x10)), 1);
	SIM_EQ(chip.Counters().slowReads, 1);
	SIM_EQ(data[0], 0xFF);

	VhalSim::SetMs(0);
	SimSpiPsram fast(Fixture(50'000'000, 8));
	PowerUp();
	ReadWindow(fast, Concat(std::vector<uint8>{ 0x03 }, Address(0x10)), 1);
	SIM_EQ(fast.Counters().slowReadAboveLimit, 1);
}


} // namespace


int main() {
	TestPowerUp();
	TestReadId();
	TestReadIdAboveLimit();
	TestLinearBurst();
	TestPageCrossAbove84();
	TestWrap32();
	TestResetPair();
	TestResetWithoutEnable();
	TestCeBoundary();
	TestIdWindowFitsAt33();
	TestIdWindowTooLongAt25();
	TestShortIdWindowAt25();
	TestShortIdWindowBoundary();
	TestAddressBeyondCapacity();
	TestIncompleteCommand();
	TestQuadAndUnknown();
	TestSlowRead();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSimSpiPsram: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSimSpiPsram: all checks passed\n");
	return 0;
}
