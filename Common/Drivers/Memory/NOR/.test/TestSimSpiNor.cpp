#include "SfdpFixtures.h"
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


// The four address bytes of a 4-byte command, most significant first.
std::vector<uint8> Address4(uint32 address) {
	return std::vector<uint8>{ static_cast<uint8>(address >> 24), static_cast<uint8>(address >> 16), static_cast<uint8>(address >> 8),
		static_cast<uint8>(address) };
}


// A stacked part of two 32 MB dies, the W25M512JW's shape with its 9Fh and ABh bytes.
SimNorFixture TwoDie(SimNorTiming timing) {
	SimNorFixture fixture;
	fixture.capacity = 64u * 1024u * 1024u;
	fixture.dieCount = 2;
	fixture.jedecId = std::array<uint8, 3>{ 0xEF, 0x61, 0x19 };
	fixture.deviceId = 0x18;
	fixture.timing = timing;
	return fixture;
}


void Erase4(SimSpiNor& chip, uint8 opcode, uint32 address) {
	WriteEnable(chip);
	Window(chip, Concat(std::vector<uint8>{ opcode }, Address4(address)));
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


// Status register 2 comes from the fixture: the CMP bit is bit 6 of the byte.
void TestStatusRegister2() {
	SimNorFixture fixture = Chip(1024 * 1024, SimNorTiming::Typical());
	fixture.status2 = 0x42;
	SimSpiNor chip(fixture);
	std::vector<uint8> status = ReadWindow(chip, std::vector<uint8>{ 0x35 }, 1);
	SIM_EQ(status[0], 0x42);
}


// A status register write needs WEL, sets the block protect bits, clears WEL and is busy for tW.
void TestWriteStatusRegister1() {
	SimSpiNor chip(Chip(1024 * 1024, SimNorTiming::Typical()));

	Window(chip, std::vector<uint8>{ 0x01, 0x04 });
	SIM_EQ(chip.Counters().writeWithoutWel, 1);
	SIM_EQ(Status(chip) & 0x1C, 0);

	WriteEnable(chip);
	Window(chip, std::vector<uint8>{ 0x01, 0x04 });
	SIM_EQ(chip.Counters().writeStatusWrites, 1);
	SIM_EQ(Status(chip) & 0x1C, 0x04);
	SIM_EQ(chip.IsBusy(), 1);
	SIM_EQ(chip.IsWriteEnabled(), 0);

	Settle(10);
	SIM_EQ(chip.IsBusy(), 0);
	SIM_EQ(Status(chip) & 0x1C, 0x04);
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


// The 4-byte opcodes (13h read, 12h program, 21h sector erase) are accepted, and no 3-byte command is counted on a part above 16 MB.
void TestFourByteOpcodes() {
	SimSpiNor chip(TwoDie(SimNorTiming::Typical()));
	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	Window(chip, std::vector<uint8>{ 0x06 });
	Window(chip, Concat(std::vector<uint8>{ 0x12 }, Address4(0x10)));
	SIM_EQ(chip.Counters().programs, 0);

	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	WriteEnable(chip);
	Window(chip, Concat(std::vector<uint8>{ 0x12 }, Concat(Address4(0x10), std::vector<uint8>{ 0x5A })));
	Settle(3);
	SIM_EQ(chip.Counters().programs, 1);
	SIM_EQ(chip.Array()[0x10], 0x5A);

	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	std::vector<uint8> data = ReadWindow(chip, Concat(std::vector<uint8>{ 0x13 }, Address4(0x10)), 1);
	SIM_EQ(data[0], 0x5A);
	SIM_EQ(chip.Counters().threeByteAboveSixteenMb, 0);
}


// C2h selects the die: the next access goes to that die's part of the array, and die 0 is active again after a reset.
void TestDieSelectRoutesAccess() {
	SimSpiNor chip(TwoDie(SimNorTiming::Typical()));
	Window(chip, std::vector<uint8>{ 0xC2, 0x01 });
	SIM_EQ(chip.ActiveDie(), 1);
	SIM_EQ(chip.Counters().dieSelects, 1);

	WriteEnable(chip);
	Window(chip, Concat(std::vector<uint8>{ 0x12 }, Concat(Address4(0x10), std::vector<uint8>{ 0x3C })));
	Settle(3);
	SIM_EQ(chip.Array()[(32u * 1024u * 1024u) + 0x10], 0x3C);
	SIM_EQ(chip.Array()[0x10], 0xFF);

	WriteEnable(chip);
	Window(chip, std::vector<uint8>{ 0x66 });
	Window(chip, std::vector<uint8>{ 0x99 });
	SIM_EQ(chip.ActiveDie(), 0);
	SIM_EQ(chip.Counters().resets, 1);
}


// An access that no C2h preceded is counted on a stacked part; each access clears the mark.
void TestAccessWithoutDieSelectCounted() {
	SimSpiNor chip(TwoDie(SimNorTiming::Typical()));
	ReadWindow(chip, Concat(std::vector<uint8>{ 0x13 }, Address4(0)), 1);
	SIM_EQ(chip.Counters().accessWithoutDieSelect, 1);

	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	ReadWindow(chip, Concat(std::vector<uint8>{ 0x13 }, Address4(0)), 1);
	SIM_EQ(chip.Counters().accessWithoutDieSelect, 1);

	ReadWindow(chip, Concat(std::vector<uint8>{ 0x13 }, Address4(0)), 1);
	SIM_EQ(chip.Counters().accessWithoutDieSelect, 2);
}


// An access with no preceding C2h on a stacked part is refused with invalidParameter and has no effect on the array. After a C2h
// the same access is accepted, and each access clears the mark.
void TestAccessWithoutDieSelectRefused() {
	SimSpiNor chip(TwoDie(SimNorTiming::Typical()));

	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	WriteEnable(chip);
	Window(chip, Concat(std::vector<uint8>{ 0x12 }, Concat(Address4(0x10), std::vector<uint8>{ 0x5A })));
	Settle(3);
	SIM_EQ(chip.Array()[0x10], 0x5A);

	std::vector<uint8> data(1, 0);
	std::vector<uint8> read = Concat(std::vector<uint8>{ 0x13 }, Address4(0x10));
	chip.Continuous(true);
	ResultStatus headerStatus = chip.WriteArray(read.data(), static_cast<uint32>(read.size()));
	ResultStatus readStatus = chip.ReadArray(data.data(), 1);
	chip.Continuous(false);
	SIM_EQ(headerStatus, ResultStatus::invalidParameter);
	SIM_EQ(readStatus, ResultStatus::invalidParameter);
	SIM_EQ(data[0], 0xFF);
	SIM_EQ(chip.Counters().accessWithoutDieSelect, 1);

	WriteEnable(chip);
	std::vector<uint8> program = Concat(std::vector<uint8>{ 0x12 }, Concat(Address4(0x10), std::vector<uint8>{ 0x00 }));
	chip.Continuous(true);
	ResultStatus programStatus = chip.WriteArray(program.data(), static_cast<uint32>(program.size()));
	chip.Continuous(false);
	SIM_EQ(programStatus, ResultStatus::invalidParameter);
	SIM_EQ(chip.Array()[0x10], 0x5A);
	SIM_EQ(chip.Counters().programs, 1);

	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	std::vector<uint8> accepted = ReadWindow(chip, Concat(std::vector<uint8>{ 0x13 }, Address4(0x10)), 1);
	SIM_EQ(accepted[0], 0x5A);
}


// A single-die part takes no C2h; one sent to it is counted. A die index past the dies is refused and counted.
void TestDieSelectBoundaries() {
	SimSpiNor single(Chip(1024 * 1024, SimNorTiming::Typical()));
	Window(single, std::vector<uint8>{ 0xC2, 0x00 });
	SIM_EQ(single.Counters().dieSelectOnSingleDie, 1);

	SimSpiNor stacked(TwoDie(SimNorTiming::Typical()));
	Window(stacked, std::vector<uint8>{ 0xC2, 0x05 });
	SIM_EQ(stacked.Counters().badDieId, 1);
	SIM_EQ(stacked.ActiveDie(), 0);
}


// C2h is accepted while a program or erase is busy, and it does not count as an ignored command.
void TestDieSelectAcceptedWhileBusy() {
	SimSpiNor chip(TwoDie(SimNorTiming::Typical()));
	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	Erase4(chip, 0x21, 0);
	SIM_EQ(chip.IsBusy(), 1);

	Window(chip, std::vector<uint8>{ 0xC2, 0x01 });
	SIM_EQ(chip.ActiveDie(), 1);
	SIM_EQ(chip.Counters().ignoredWhileBusy, 0);
}


// A chip erase clears the active die only.
void TestChipEraseOneDie() {
	SimSpiNor chip(TwoDie(SimNorTiming::Typical()));
	Window(chip, std::vector<uint8>{ 0xC2, 0x01 });
	Program(chip, 0x10, std::vector<uint8>{ 0x00 });
	Settle(3);
	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	Program(chip, 0x10, std::vector<uint8>{ 0x00 });
	Settle(3);

	Window(chip, std::vector<uint8>{ 0xC2, 0x00 });
	WriteEnable(chip);
	Window(chip, std::vector<uint8>{ 0xC7 });
	Settle(40000);
	SIM_EQ(chip.Array()[0x10], 0xFF);
	SIM_EQ(chip.Array()[(32u * 1024u * 1024u) + 0x10], 0x00);
	SIM_EQ(chip.Counters().chipErases, 1);
}


// A 1 MB part with its block protect bits set in the status register.
SimNorFixture Protected(uint8 protection, SimNorTiming timing) {
	SimNorFixture fixture = Chip(1024 * 1024, timing);
	fixture.protection = protection;
	return fixture;
}


// BP = 001 with TB = 0 protects the top 256 KB (0xC0000 to 0xFFFFF). A program or an erase in it is refused and counted, and the
// status register shows the bits. The bottom of the array is still writable.
void TestBlockProtectTop() {
	SimSpiNor chip(Protected(0x04, SimNorTiming::Typical()));
	SIM_EQ(Status(chip) & 0x1C, 0x04);

	Program(chip, 0xC0000, std::vector<uint8>{ 0x00 });
	Settle(3);
	SIM_EQ(chip.Counters().protectedWrite, 1);
	SIM_EQ(chip.Array()[0xC0000], 0xFF);

	Erase(chip, 0x20, 0xFF000);
	SIM_EQ(chip.Counters().protectedWrite, 2);
	SIM_EQ(chip.Counters().sectorErases, 0);

	Program(chip, 0xBFFFF, std::vector<uint8>{ 0x00 });
	Settle(3);
	SIM_EQ(chip.Counters().protectedWrite, 2);
	SIM_EQ(chip.Array()[0xBFFFF], 0x00);
}


// SEC = 1 with TB = 1 and BP = 001 protects the bottom 4 KB sector only. A chip erase is refused while any region is protected.
void TestSectorProtectBottomAndChipErase() {
	SimSpiNor chip(Protected(0x40 | 0x20 | 0x04, SimNorTiming::Typical()));

	Program(chip, 0x0000, std::vector<uint8>{ 0x00 });
	SIM_EQ(chip.Counters().protectedWrite, 1);
	Program(chip, 0x1000, std::vector<uint8>{ 0x00 });
	Settle(3);
	SIM_EQ(chip.Counters().programs, 1);

	WriteEnable(chip);
	Window(chip, std::vector<uint8>{ 0xC7 });
	SIM_EQ(chip.Counters().protectedWrite, 2);
	SIM_EQ(chip.Counters().chipErases, 0);
	SIM_EQ(chip.Array()[0x1000], 0x00);
}


// Rule 9: 5Ah takes a 3-byte address and one dummy byte (eight clocks), then gives the SFDP bytes from the address, FFh past their end.
// The dummy byte is not data: a read that omits it gets FFh from the first byte, so the read checks the clocks as well. A part with
// no SFDP answers FFh to every byte. The bytes are the S25FL128L's (SfdpFixtures.h).
void TestSfdpReadBytes() {
	SimSpiNor chip(S25Fl128lFixture(S25Fl128lSfdpSpace()));

	std::vector<uint8> header = ReadWindow(chip, std::vector<uint8>{ 0x5A, 0x00, 0x00, 0x00, 0xFF }, 8);
	SIM_EQ(header[0], 0x53);
	SIM_EQ(header[1], 0x46);
	SIM_EQ(header[2], 0x44);
	SIM_EQ(header[3], 0x50);
	SIM_EQ(header[4], 0x06);
	SIM_EQ(header[5], 0x01);
	SIM_EQ(header[6], 0x01);
	SIM_EQ(header[7], 0xFF);

	std::vector<uint8> basic = ReadWindow(chip, std::vector<uint8>{ 0x5A, 0x00, 0x03, 0x00, 0xFF }, 4);
	SIM_EQ(basic[0], 0xE5);
	SIM_EQ(basic[1], 0x20);
	SIM_EQ(basic[2], 0xFB);
	SIM_EQ(basic[3], 0xFF);

	std::vector<uint8> end = ReadWindow(chip, std::vector<uint8>{ 0x5A, 0x00, 0x03, 0x3C, 0xFF }, 6);
	SIM_EQ(end[0], 0xE8);
	SIM_EQ(end[1], 0x50);
	SIM_EQ(end[2], 0xF8);
	SIM_EQ(end[3], 0xA1);
	SIM_EQ(end[4], 0xFF);
	SIM_EQ(end[5], 0xFF);

	std::vector<uint8> noDummy = ReadWindow(chip, std::vector<uint8>{ 0x5A, 0x00, 0x00, 0x00 }, 1);
	SIM_EQ(noDummy[0], 0xFF);

	SIM_EQ(chip.Counters().sfdpReads, 4);
	SIM_EQ(chip.Counters().unknownCommands, 0);

	SimSpiNor blank(Chip(1024 * 1024, SimNorTiming::Typical()));
	std::vector<uint8> none = ReadWindow(blank, std::vector<uint8>{ 0x5A, 0x00, 0x00, 0x00, 0xFF }, 2);
	SIM_EQ(none[0], 0xFF);
	SIM_EQ(none[1], 0xFF);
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
	TestStatusRegister2();
	TestWriteStatusRegister1();
	TestModeCommandsCounted();
	TestThreeByteAboveSixteenMb();
	TestAddressBeyondCapacity();
	TestFourByteOpcodes();
	TestDieSelectRoutesAccess();
	TestAccessWithoutDieSelectCounted();
	TestAccessWithoutDieSelectRefused();
	TestDieSelectBoundaries();
	TestDieSelectAcceptedWhileBusy();
	TestChipEraseOneDie();
	TestBlockProtectTop();
	TestSectorProtectBottomAndChipErase();
	TestSfdpReadBytes();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSimSpiNor: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSimSpiNor: all checks passed\n");
	return 0;
}
