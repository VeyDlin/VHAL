#include "SimSpiNor.h"
#include <cstdio>
#include <vector>


// Host tests of the chip model that the NOR driver tests run against. The model is checked here on the bytes of the chip-select
// windows, rule by rule of section 8.1 of the design: each rule has a test that breaks it when the model is wrong.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSimSpiNor.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define SIM_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// The JEDEC ID bytes and the device ID of the W25Q128JV: 9Fh gives EFh, 70h and 18h (8.1.1, extract line 1181), and ABh gives 17h.
SimNorFixture Chip(uint32 capacity, SimNorTiming timing) {
	SimNorFixture fixture;
	fixture.capacity = capacity;
	fixture.jedecId = std::array<uint8, 3>{ 0xEF, 0x70, 0x18 };
	fixture.deviceId = 0x17;
	fixture.timing = timing;
	return fixture;
}


// A command window of bytes the driver writes.
void Window(SimSpiNor& chip, const std::vector<uint8>& bytes) {
	chip.Continuous(true);
	chip.WriteArray(bytes.data(), static_cast<uint32>(bytes.size()));
	chip.Continuous(false);
}


// A command window that reads count bytes after its command bytes.
std::vector<uint8> ReadWindow(SimSpiNor& chip, const std::vector<uint8>& command, uint32 count) {
	std::vector<uint8> data(count, 0);
	chip.Continuous(true);
	chip.WriteArray(command.data(), static_cast<uint32>(command.size()));
	chip.ReadArray(data.data(), count);
	chip.Continuous(false);
	return data;
}


// The three address bytes of a 3-byte command, most significant first.
std::vector<uint8> Address(uint32 address) {
	return std::vector<uint8>{ static_cast<uint8>(address >> 16), static_cast<uint8>(address >> 8), static_cast<uint8>(address) };
}


std::vector<uint8> Concat(std::vector<uint8> head, const std::vector<uint8>& tail) {
	head.insert(head.end(), tail.begin(), tail.end());
	return head;
}


// The bytes of a page program or erase: write enable first, then the command.
void WriteEnable(SimSpiNor& chip) {
	Window(chip, std::vector<uint8>{ 0x06 });
}


void Program(SimSpiNor& chip, uint32 address, const std::vector<uint8>& data) {
	WriteEnable(chip);
	Window(chip, Concat(Concat(std::vector<uint8>{ 0x02 }, Address(address)), data));
}


void Erase(SimSpiNor& chip, uint8 opcode, uint32 address) {
	WriteEnable(chip);
	Window(chip, Concat(std::vector<uint8>{ opcode }, Address(address)));
}


uint8 Status(SimSpiNor& chip) {
	return ReadWindow(chip, std::vector<uint8>{ 0x05 }, 1)[0];
}


// Moves the simulated clock by ms.
void Settle(uint32 ms) {
	VhalSim::AdvanceMs(ms);
}


// A program clears bits: the AND of the old and the new value stays, with no error.
void TestProgramOnlyClearsBits() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Erase(chip, 0x20, 0);
	Settle(45);

	Program(chip, 0x100, std::vector<uint8>{ 0xF0 });
	Settle(3);
	SIM_EQ(chip.Array()[0x100], 0xF0);

	Program(chip, 0x100, std::vector<uint8>{ 0x0F });
	Settle(3);
	SIM_EQ(chip.Array()[0x100], 0x00);
	SIM_EQ(chip.Counters().programs, 2);
}


// A page program wraps at the page end: 20 bytes from 0xF0 fill 0xF0 to 0xFF and then 0x00 to 0x03.
void TestPageProgramWraps() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Erase(chip, 0x20, 0);
	Settle(45);

	std::vector<uint8> data;
	for (uint8 index = 0; index < 20; index++) {
		data.push_back(static_cast<uint8>(0x10 + index));
	}
	Program(chip, 0xF0, data);
	Settle(3);

	SIM_EQ(chip.Array()[0xF0], 0x10);
	SIM_EQ(chip.Array()[0xFF], 0x1F);
	SIM_EQ(chip.Array()[0x00], 0x20);
	SIM_EQ(chip.Array()[0x03], 0x23);
	SIM_EQ(chip.Array()[0x04], 0xFF);
}


// Program and erase need a prior write enable. Without it the command is refused and counted, and the array does not change. The
// latch clears after each program or erase, so a second command needs its own write enable.
void TestWriteNeedsEnable() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));

	Window(chip, Concat(std::vector<uint8>{ 0x02 }, Concat(Address(0), std::vector<uint8>{ 0x00 })));
	SIM_EQ(chip.Counters().writeWithoutWel, 1);
	SIM_EQ(chip.Array()[0], 0xFF);

	Program(chip, 0, std::vector<uint8>{ 0x00 });
	Settle(3);
	SIM_EQ(chip.Counters().writeWithoutWel, 1);
	SIM_EQ(chip.Array()[0], 0x00);

	Window(chip, Concat(std::vector<uint8>{ 0x02 }, Concat(Address(0), std::vector<uint8>{ 0x55 })));
	SIM_EQ(chip.Counters().writeWithoutWel, 2);
	SIM_EQ(chip.Array()[0], 0x00);

	Window(chip, Concat(std::vector<uint8>{ 0x20 }, Address(0)));
	SIM_EQ(chip.Counters().writeWithoutWel, 3);
	SIM_EQ(chip.Array()[0], 0x00);
}


// A 4 KB erase is busy for the datasheet time: the status register shows BUSY until the time has passed, and then it clears.
void TestEraseBusyWindow() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Erase(chip, 0x20, 0);
	SIM_EQ(chip.IsBusy(), 1);
	SIM_EQ(Status(chip) & 0x01, 1);

	Settle(44);
	SIM_EQ(chip.IsBusy(), 1);

	Settle(1);
	SIM_EQ(chip.IsBusy(), 0);
	SIM_EQ(Status(chip) & 0x01, 0);
}


// The maximum times are used when the fixture says so: a 4 KB erase at 400 ms.
void TestMaximumTimingUsed() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Maximum()));
	Erase(chip, 0x20, 0);

	Settle(399);
	SIM_EQ(chip.IsBusy(), 1);

	Settle(1);
	SIM_EQ(chip.IsBusy(), 0);
}


// While BUSY, every command but the status read is ignored and counted; the read returns 0xFF. The write enable sent in that time
// does not take effect.
void TestCommandsIgnoredWhileBusy() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Erase(chip, 0x20, 0);

	Window(chip, std::vector<uint8>{ 0x06 });
	SIM_EQ(chip.Counters().ignoredWhileBusy, 1);

	std::vector<uint8> read = ReadWindow(chip, Concat(std::vector<uint8>{ 0x03 }, Address(0)), 2);
	SIM_EQ(chip.Counters().ignoredWhileBusy, 2);
	SIM_EQ(read[0], 0xFF);
	SIM_EQ(read[1], 0xFF);

	Settle(45);
	SIM_EQ(Status(chip) & 0x02, 0);
	SIM_EQ(chip.Counters().ignoredWhileBusy, 2);
}


// An erase starts on its own boundary. A misaligned erase is refused and counted, and nothing is erased.
void TestEraseAlignment() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Program(chip, 0x1000, std::vector<uint8>{ 0x00 });
	Settle(3);

	Erase(chip, 0x20, 0x1001);
	SIM_EQ(chip.Counters().misalignedErase, 1);
	SIM_EQ(chip.Array()[0x1000], 0x00);

	Erase(chip, 0x20, 0x1000);
	Settle(45);
	SIM_EQ(chip.Counters().misalignedErase, 1);
	SIM_EQ(chip.Array()[0x1000], 0xFF);
}


// The 32 KB and 64 KB erases clear exactly their unit: the byte before the unit is not touched.
void TestBlockErases() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Program(chip, 0x7FFF, std::vector<uint8>{ 0x00 });
	Settle(3);
	Program(chip, 0x8000, std::vector<uint8>{ 0x00 });
	Settle(3);
	SIM_EQ(chip.Counters().ignoredWhileBusy, 0);
	SIM_EQ(chip.Array()[0x8000], 0x00);

	Erase(chip, 0x52, 0x8000);
	Settle(120);
	SIM_EQ(chip.Array()[0x8000], 0xFF);
	SIM_EQ(chip.Array()[0xFFFF], 0xFF);
	SIM_EQ(chip.Array()[0x7FFF], 0x00);
	SIM_EQ(chip.Counters().block32Erases, 1);

	Program(chip, 0x10000, std::vector<uint8>{ 0x00 });
	Settle(3);
	Erase(chip, 0xD8, 0x10000);
	Settle(150);
	SIM_EQ(chip.Array()[0x10000], 0xFF);
	SIM_EQ(chip.Array()[0x1FFFF], 0xFF);
	SIM_EQ(chip.Counters().block64Erases, 1);
}


// The chip erase clears the whole array, and it is busy for the chip-erase time.
void TestChipErase() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Program(chip, 0x12345, std::vector<uint8>{ 0x00 });
	Settle(3);

	WriteEnable(chip);
	Window(chip, std::vector<uint8>{ 0xC7 });
	SIM_EQ(chip.IsBusy(), 1);

	Settle(40000);
	SIM_EQ(chip.IsBusy(), 0);
	SIM_EQ(chip.Array()[0x12345], 0xFF);
	SIM_EQ(chip.Array()[0x00000], 0xFF);
	SIM_EQ(chip.Counters().chipErases, 1);
}


// An erase with one of its three address bytes is incomplete: it is counted, and nothing is erased.
void TestIncompleteCommand() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Program(chip, 0, std::vector<uint8>{ 0x00 });
	Settle(3);

	WriteEnable(chip);
	Window(chip, std::vector<uint8>{ 0x20, 0x00 });
	SIM_EQ(chip.Counters().incompleteCommand, 1);
	SIM_EQ(chip.Array()[0], 0x00);
}


// Power down ignores every command but the release, and the release brings the device back and reads the device ID.
void TestPowerDown() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));

	Window(chip, std::vector<uint8>{ 0xB9 });
	SIM_EQ(Status(chip), 0xFF);
	SIM_EQ(chip.Counters().ignoredPowerDown, 1);

	std::vector<uint8> device = ReadWindow(chip, std::vector<uint8>{ 0xAB, 0x00, 0x00, 0x00 }, 1);
	SIM_EQ(device[0], 0x17);
	SIM_EQ(Status(chip) & 0x01, 0);
	SIM_EQ(chip.Counters().ignoredPowerDown, 1);
}


// The reset needs enable reset followed at once by reset. Another command in between cancels the enable. A reset clears the latch.
void TestResetSequence() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));

	WriteEnable(chip);
	SIM_EQ(Status(chip) & 0x02, 2);
	Window(chip, std::vector<uint8>{ 0x66 });
	Window(chip, std::vector<uint8>{ 0x05 });
	Window(chip, std::vector<uint8>{ 0x99 });
	SIM_EQ(chip.Counters().resets, 0);
	SIM_EQ(Status(chip) & 0x02, 2);

	Window(chip, std::vector<uint8>{ 0x66 });
	Window(chip, std::vector<uint8>{ 0x99 });
	SIM_EQ(chip.Counters().resets, 1);
	SIM_EQ(Status(chip) & 0x02, 0);
}


// The JEDEC ID is the fixture's three bytes.
void TestJedecId() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	std::vector<uint8> id = ReadWindow(chip, std::vector<uint8>{ 0x9F }, 3);
	SIM_EQ(id[0], 0xEF);
	SIM_EQ(id[1], 0x70);
	SIM_EQ(id[2], 0x18);
}


// The mode commands and the extended address register are counted, and they change nothing.
void TestModeCommandsCounted() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Window(chip, std::vector<uint8>{ 0xB7 });
	Window(chip, std::vector<uint8>{ 0xE9 });
	Window(chip, std::vector<uint8>{ 0xC5, 0x00 });
	SIM_EQ(chip.Counters().modeCommands, 3);
}


// A part above 16 MB takes 3-byte commands that reach only the lower 16 MB, and each one is counted.
void TestThreeByteAboveSixteenMb() {
	SimSpiNor chip(Chip(32u * 1024u * 1024u, SimNorTiming::Typical()));
	Program(chip, 0x000000, std::vector<uint8>{ 0x5A });
	Settle(3);

	std::vector<uint8> data = ReadWindow(chip, Concat(std::vector<uint8>{ 0x03 }, Address(0)), 1);
	SIM_EQ(data[0], 0x5A);
	SIM_EQ(chip.Counters().threeByteAboveSixteenMb, 2);
}


// An address past the capacity of a part up to 16 MB is refused and counted, and no byte changes.
void TestAddressBeyondCapacity() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));
	Program(chip, 0x200000, std::vector<uint8>{ 0x00 });
	Settle(3);
	SIM_EQ(chip.Counters().addressBeyondCapacity, 1);
	SIM_EQ(chip.Counters().programs, 0);
}


} // namespace


int main() {
	TestProgramOnlyClearsBits();
	TestPageProgramWraps();
	TestWriteNeedsEnable();
	TestEraseBusyWindow();
	TestMaximumTimingUsed();
	TestCommandsIgnoredWhileBusy();
	TestEraseAlignment();
	TestBlockErases();
	TestChipErase();
	TestIncompleteCommand();
	TestPowerDown();
	TestResetSequence();
	TestJedecId();
	TestModeCommandsCounted();
	TestThreeByteAboveSixteenMb();
	TestAddressBeyondCapacity();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSimSpiNor: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSimSpiNor: all checks passed\n");
	return 0;
}
