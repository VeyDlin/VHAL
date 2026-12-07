#include "SimCheck.h"
#include "FakeGpio.h"
#include "FakeLine.h"
#include "ScriptedLink.h"
#include <Protocols/Modbus/ModbusServer.h>
#include <Protocols/Modbus/RTU/RtuFramer.h>
#include <Protocols/Modbus/RTU/RtuTransport.h>
#include <Utilities/Data/RegisterMap/RegisterView.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <vector>


// The server over a simulated RS-485 line: a request is put on the line, the server's Process answers it, and the reply bytes are
// read back from the line's sent bytes. The expected replies are hand-worked from the function layouts and sealed with the library CRC.


uint16 setpoint = 0;
uint16 counterValue = 0;
bool relayOn = false;
uint16 readOnlyValue = 0x0102;
uint16 pendingSecond = 0;


bool CheckSetpoint(uint16 value) {
	return value <= 100;
}


uint16 ReadOnlyValue() {
	return readOnlyValue;
}


uint16 ReadChipTemperature() {
	return 0x0042;
}


ResultStatus FailingSet(uint16 value) {
	pendingSecond = value;
	return ResultStatus::error;
}


using MainView = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0000, Variable(&setpoint, &CheckSetpoint))
		.HoldingRegisters(0x0001, Computed(&ReadOnlyValue))
		.HoldingRegisters(0x0002, Variable(&counterValue))
		.InputRegisters(0x0010, Computed(&ReadChipTemperature))
		.Coils(0x0000, Variable(&relayOn));
}>;


using HoldingOnlyView = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0000, Variable(&setpoint));
}>;


using FailingView = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0000, Variable(&setpoint))
		.HoldingRegisters(0x0001, Computed(&ReadOnlyValue, &FailingSet));
}>;


using Link = RtuTransport<FakeLine, FakeGpio, +[] {
	return RtuBuilder()
		.Clock<&SimClockUs>();
}>;


using MainServer = ModbusServer<Link, RtuFramer, MainView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


using HoldingServer = ModbusServer<Link, RtuFramer, HoldingOnlyView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


using FailingServer = ModbusServer<Link, RtuFramer, FailingView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


struct Served {
	ResultStatus status;
	std::vector<uint8> reply;
};


// Puts one request on the line, one character time apart, and runs Process until it returns something other than timeout. The reply
// is the bytes the line sent during the call.
template<typename Server>
Served Serve(FakeLine& line, Server& server, const std::vector<uint8>& request) {
	std::size_t before = line.Sent().size();
	uint64 start = simNowUs + 1000;

	for (std::size_t index = 0; index < request.size(); index++) {
		line.ScheduleByte(start + index * 1145, request[index]);
	}

	ResultStatus status = ResultStatus::timeout;
	for (int step = 0; step < 200000 && status == ResultStatus::timeout; step++) {
		status = server.Process();
	}

	std::vector<uint8> reply;
	for (std::size_t index = before; index < line.Sent().size(); index++) {
		reply.push_back(line.Sent()[index].value);
	}

	return Served{status, reply};
}


void SetLine(FakeLine& line) {
	FakeLine::Parameters parameters;
	parameters.baudRate = 9600;
	line.SetParameters(parameters);
}


void ResetState() {
	setpoint = 0;
	counterValue = 0;
	relayOn = false;
	readOnlyValue = 0x0102;
	pendingSecond = 0;
	simNowUs = 1000000;
	simCriticalDepth = 0;
}


void TestReadsAnswerWithTheViewValues() {
	ResetState();
	setpoint = 0x0011;
	counterValue = 0x0203;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	Served holding = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x03}));
	SIM_EXPECT(holding.status == ResultStatus::ok);
	SIM_EXPECT((holding.reply == ScriptedSeal({0x01, 0x03, 0x06, 0x00, 0x11, 0x01, 0x02, 0x02, 0x03})));

	Served input = Serve(line, server, ScriptedSeal({0x01, 0x04, 0x00, 0x10, 0x00, 0x01}));
	SIM_EXPECT((input.reply == ScriptedSeal({0x01, 0x04, 0x02, 0x00, 0x42})));

	relayOn = true;
	Served coil = Serve(line, server, ScriptedSeal({0x01, 0x01, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((coil.reply == ScriptedSeal({0x01, 0x01, 0x01, 0x01})));
}


// Exceptions: 02 for a range outside the view and for a wrap past 0xFFFF, 03 for a quantity of zero or over the limit.
void TestReadExceptions() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	Served outside = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x01, 0x00, 0x00, 0x01}));
	SIM_EXPECT((outside.reply == ScriptedSeal({0x01, 0x83, 0x02})));

	Served none = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x00}));
	SIM_EXPECT((none.reply == ScriptedSeal({0x01, 0x83, 0x03})));

	Served tooMany = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x7E}));
	SIM_EXPECT((tooMany.reply == ScriptedSeal({0x01, 0x83, 0x03})));
}


// Check 9: a rejected value gives 03 and writes nothing; an echoed write changes the variable.
void TestWriteSingleRegister() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	Served written = Serve(line, server, ScriptedSeal({0x01, 0x06, 0x00, 0x00, 0x00, 0x2A}));
	SIM_EXPECT((written.reply == ScriptedSeal({0x01, 0x06, 0x00, 0x00, 0x00, 0x2A})));
	SIM_EXPECT(setpoint == 42);

	Served rejected = Serve(line, server, ScriptedSeal({0x01, 0x06, 0x00, 0x00, 0x00, 0xC8}));
	SIM_EXPECT((rejected.reply == ScriptedSeal({0x01, 0x86, 0x03})));
	SIM_EXPECT(setpoint == 42);
}


// Check 9: a batch with a read-only entry in the middle writes nothing, and gets exception 02.
void TestBatchWithReadOnlyEntryWritesNothing() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);
	setpoint = 42;

	Served batch = Serve(line, server, ScriptedSeal({0x01, 0x10, 0x00, 0x00, 0x00, 0x03, 0x06, 0x00, 0x05, 0x00, 0x06, 0x00, 0x07}));
	SIM_EXPECT((batch.reply == ScriptedSeal({0x01, 0x90, 0x02})));
	SIM_EXPECT(setpoint == 42);
	SIM_EXPECT(counterValue == 0);
}


// Check 9: a batch that crosses 0xFFFF gives 02 and changes nothing.
void TestBatchPastTheEndIsRefused() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);
	counterValue = 7;

	Served wrap = Serve(line, server, ScriptedSeal({0x01, 0x10, 0xFF, 0xFE, 0x00, 0x04, 0x08, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04}));
	SIM_EXPECT((wrap.reply == ScriptedSeal({0x01, 0x90, 0x02})));
	SIM_EXPECT(counterValue == 7);
	SIM_EXPECT(setpoint == 0);
}


// A batch that fits writes every entry, and its reply echoes the address and the quantity.
void TestBatchWritesTheWholeRange() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	Served batch = Serve(line, server, ScriptedSeal({0x01, 0x10, 0x00, 0x02, 0x00, 0x01, 0x02, 0x00, 0x09}));
	SIM_EXPECT((batch.reply == ScriptedSeal({0x01, 0x10, 0x00, 0x02, 0x00, 0x01})));
	SIM_EXPECT(counterValue == 9);
}


void TestWriteCoilsAndSingleCoil() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	Served coils = Serve(line, server, ScriptedSeal({0x01, 0x0F, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01}));
	SIM_EXPECT((coils.reply == ScriptedSeal({0x01, 0x0F, 0x00, 0x00, 0x00, 0x01})));
	SIM_EXPECT(relayOn);

	Served single = Serve(line, server, ScriptedSeal({0x01, 0x05, 0x00, 0x00, 0x00, 0x00}));
	SIM_EXPECT((single.reply == ScriptedSeal({0x01, 0x05, 0x00, 0x00, 0x00, 0x00})));
	SIM_EXPECT(!relayOn);

	Served badValue = Serve(line, server, ScriptedSeal({0x01, 0x05, 0x00, 0x00, 0x12, 0x34}));
	SIM_EXPECT((badValue.reply == ScriptedSeal({0x01, 0x85, 0x03})));
}


// A function code the view does not enable gets exception 01, and so does a table the view does not have.
void TestDisabledFunctionCodesGetException01() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	Served unknown = Serve(line, server, ScriptedSeal({0x01, 0x07}));
	SIM_EXPECT((unknown.reply == ScriptedSeal({0x01, 0x87, 0x01})));

	Served discrete = Serve(line, server, ScriptedSeal({0x01, 0x02, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((discrete.reply == ScriptedSeal({0x01, 0x82, 0x01})));
}


void TestHoldingOnlyServerDoesNotEnableCoils() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	HoldingServer server(link);

	Served coils = Serve(line, server, ScriptedSeal({0x01, 0x01, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((coils.reply == ScriptedSeal({0x01, 0x81, 0x01})));

	Served read = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((read.reply == ScriptedSeal({0x01, 0x03, 0x02, 0x00, 0x00})));
}


// A bad CRC and a frame for another slave get no reply.
void TestBadCrcAndOtherSlaveGetNoReply() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	std::vector<uint8> bad = ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x01});
	bad[bad.size() - 1] = static_cast<uint8>(bad[bad.size() - 1] ^ 0xFF);
	Served badCrc = Serve(line, server, bad);
	SIM_EXPECT(badCrc.status == ResultStatus::crcError);
	SIM_EXPECT(badCrc.reply.empty());

	Served other = Serve(line, server, ScriptedSeal({0x02, 0x03, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT(other.status == ResultStatus::ok);
	SIM_EXPECT(other.reply.empty());
}


// A broadcast write runs and gets no reply. A broadcast read is ignored.
void TestBroadcastWritesRunWithoutReply() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	MainServer server(link);

	Served write = Serve(line, server, ScriptedSeal({0x00, 0x06, 0x00, 0x00, 0x00, 0x07}));
	SIM_EXPECT(write.status == ResultStatus::ok);
	SIM_EXPECT(write.reply.empty());
	SIM_EXPECT(setpoint == 7);

	Served read = Serve(line, server, ScriptedSeal({0x00, 0x03, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT(read.status == ResultStatus::ok);
	SIM_EXPECT(read.reply.empty());
}


// Check 9: a set function that fails in the middle of a batch gives 04. The entries before it stay written, as the docs say.
void TestSetFailureGivesException04() {
	ResetState();
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	FailingServer server(link);

	Served batch = Serve(line, server, ScriptedSeal({0x01, 0x10, 0x00, 0x00, 0x00, 0x02, 0x04, 0x00, 0x21, 0x00, 0x22}));
	SIM_EXPECT((batch.reply == ScriptedSeal({0x01, 0x90, 0x04})));
	SIM_EXPECT(setpoint == 0x21);
	SIM_EXPECT(pendingSecond == 0x22);
}


uint64 smallWide = 0;
uint32 middleWide = 0;
int wideReads = 0;


// The value changes on each read, so two reads of one entry would give halves from two snapshots.
uint64 ReadWide() {
	wideReads++;
	return 0x1000200030004000ULL + static_cast<uint64>(wideReads);
}


using WideView = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0000, Variable(&smallWide))
		.HoldingRegisters(0x0004, Variable(&middleWide))
		.HoldingRegisters(0x0006, Computed(&ReadWide));
}>;


using WideServer = ModbusServer<Link, RtuFramer, WideView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


// A 64-bit entry at words 6 to 9 crosses the eight-word chunk of a read of ten words. The entry is read once, so the reply carries one
// snapshot: the last word is 0x4001 for the one read.
void TestWideEntryIsReadOnce() {
	ResetState();
	smallWide = 0;
	middleWide = 0;
	wideReads = 0;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	WideServer server(link);

	Served reply = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x0A}));
	SIM_EXPECT(wideReads == 1);
	SIM_EXPECT((reply.reply == ScriptedSeal({0x01, 0x03, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x40, 0x01})));
}


int countedCoilReads = 0;
int countedTwelveReads = 0;


bool CountedCoil() {
	countedCoilReads++;
	return true;
}


std::array<bool, 12> CountedTwelve() {
	countedTwelveReads++;
	return {true, false, true, true, false, false, false, true, true, false, true, false};
}


using CoilCountView = RegisterView<+[] {
	return RegisterViewBuilder()
		.Coils(0x0000, Computed(&CountedCoil))
		.Coils(0x0001, Computed(&CountedTwelve));
}>;


using CoilCountServer = ModbusServer<Link, RtuFramer, CoilCountView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


// A read of 13 coils from address 0 crosses the eight-bit mark of the twelve-bit entry. Each entry is read once per request, so each
// source runs once. The bits are packed least significant first: positions 0 to 7 are 1,1,0,1,1,0,0,0 (0x1B), and positions 8 to 12
// are 1,1,0,1,0 (0x0B). Position 0 is the computed coil, and positions 1 to 12 are the twelve elements in order.
void TestCoilReadsReadEachEntryOnce() {
	ResetState();
	countedCoilReads = 0;
	countedTwelveReads = 0;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	CoilCountServer server(link);

	Served reply = Serve(line, server, ScriptedSeal({0x01, 0x01, 0x00, 0x00, 0x00, 0x0D}));
	SIM_EXPECT(countedCoilReads == 1);
	SIM_EXPECT(countedTwelveReads == 1);
	SIM_EXPECT((reply.reply == ScriptedSeal({0x01, 0x01, 0x02, 0x1B, 0x0B})));
}


std::array<bool, 8> coilBank{};
std::array<uint16, 3> holdingBank{ 1, 2, 3 };


using BlockView = RegisterView<+[] {
	return RegisterViewBuilder()
		.Coils(0x0000, Variable(&coilBank))
		.HoldingRegisters(0x0000, Variable(&holdingBank));
}>;


using BlockServer = ModbusServer<Link, RtuFramer, BlockView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


// FC05 to coil 3 of an eight-coil block: the reply echoes the request (value FF00 is on), and only coil 3 is set.
void TestWriteSingleCoilOfABlock() {
	ResetState();
	coilBank = {};
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	BlockServer server(link);

	Served single = Serve(line, server, ScriptedSeal({0x01, 0x05, 0x00, 0x03, 0xFF, 0x00}));
	SIM_EXPECT(single.status == ResultStatus::ok);
	SIM_EXPECT((single.reply == ScriptedSeal({0x01, 0x05, 0x00, 0x03, 0xFF, 0x00})));
	SIM_EXPECT(!coilBank[0] && !coilBank[1] && !coilBank[2]);
	SIM_EXPECT(coilBank[3]);
	SIM_EXPECT(!coilBank[4] && !coilBank[5] && !coilBank[6] && !coilBank[7]);
}


// FC06 to element 1 of a three-register block: the reply echoes the request, and only element 1 changes.
void TestWriteSingleRegisterOfABlock() {
	ResetState();
	holdingBank = { 1, 2, 3 };
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	BlockServer server(link);

	Served single = Serve(line, server, ScriptedSeal({0x01, 0x06, 0x00, 0x01, 0x12, 0x34}));
	SIM_EXPECT(single.status == ResultStatus::ok);
	SIM_EXPECT((single.reply == ScriptedSeal({0x01, 0x06, 0x00, 0x01, 0x12, 0x34})));
	SIM_EXPECT(holdingBank[0] == 1);
	SIM_EXPECT(holdingBank[1] == 0x1234);
	SIM_EXPECT(holdingBank[2] == 3);
}


// FC15 to coil 3 of an eight-coil block: the reply echoes the start and the count, and only coil 3 is set.
void TestWriteMultipleCoilsOfABlock() {
	ResetState();
	coilBank = {};
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	BlockServer server(link);

	Served multiple = Serve(line, server, ScriptedSeal({0x01, 0x0F, 0x00, 0x03, 0x00, 0x01, 0x01, 0x01}));
	SIM_EXPECT(multiple.status == ResultStatus::ok);
	SIM_EXPECT((multiple.reply == ScriptedSeal({0x01, 0x0F, 0x00, 0x03, 0x00, 0x01})));
	SIM_EXPECT(!coilBank[0] && !coilBank[1] && !coilBank[2]);
	SIM_EXPECT(coilBank[3]);
	SIM_EXPECT(!coilBank[4] && !coilBank[5] && !coilBank[6] && !coilBank[7]);
}


// FC16 to element 1 of a three-register block: the reply echoes the start and the count, and only element 1 changes.
void TestWriteMultipleRegistersOfABlock() {
	ResetState();
	holdingBank = { 1, 2, 3 };
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	BlockServer server(link);

	Served multiple = Serve(line, server, ScriptedSeal({0x01, 0x10, 0x00, 0x01, 0x00, 0x01, 0x02, 0x12, 0x34}));
	SIM_EXPECT(multiple.status == ResultStatus::ok);
	SIM_EXPECT((multiple.reply == ScriptedSeal({0x01, 0x10, 0x00, 0x01, 0x00, 0x01})));
	SIM_EXPECT(holdingBank[0] == 1);
	SIM_EXPECT(holdingBank[1] == 0x1234);
	SIM_EXPECT(holdingBank[2] == 3);
}


// The wire bytes of a four-register write and read, and of a sixteen-coil packed write and read, over a view of those values. The
// expected bytes are worked by hand: the register bytes big-endian, the coil bytes least significant bit first (0xA5 is coils 0, 2, 5
// and 7 on, and 0x3C is coils 10 to 13 on). The bytes are the ones the word and coil buffers gave before they were removed.
std::array<uint16, 4> quadRegisters{};
std::array<bool, 16> sixteenCoils{};


using QuadView = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0000, Variable(&quadRegisters))
		.Coils(0x0000, Variable(&sixteenCoils));
}>;


using QuadServer = ModbusServer<Link, RtuFramer, QuadView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


void TestFourRegistersAndSixteenCoilsOnTheWire() {
	ResetState();
	quadRegisters = {};
	sixteenCoils = {};
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	QuadServer server(link);

	Served registers = Serve(line, server, ScriptedSeal({0x01, 0x10, 0x00, 0x00, 0x00, 0x04, 0x08, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04}));
	SIM_EXPECT(registers.status == ResultStatus::ok);
	SIM_EXPECT((registers.reply == ScriptedSeal({0x01, 0x10, 0x00, 0x00, 0x00, 0x04})));
	SIM_EXPECT(quadRegisters[0] == 1 && quadRegisters[1] == 2 && quadRegisters[2] == 3 && quadRegisters[3] == 4);

	Served readRegisters = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x04}));
	SIM_EXPECT((readRegisters.reply == ScriptedSeal({0x01, 0x03, 0x08, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04})));

	Served coils = Serve(line, server, ScriptedSeal({0x01, 0x0F, 0x00, 0x00, 0x00, 0x10, 0x02, 0xA5, 0x3C}));
	SIM_EXPECT(coils.status == ResultStatus::ok);
	SIM_EXPECT((coils.reply == ScriptedSeal({0x01, 0x0F, 0x00, 0x00, 0x00, 0x10})));
	SIM_EXPECT(sixteenCoils[0] && !sixteenCoils[1] && sixteenCoils[2] && !sixteenCoils[3] && !sixteenCoils[4] && sixteenCoils[5] && !sixteenCoils[6] && sixteenCoils[7]);
	SIM_EXPECT(!sixteenCoils[8] && !sixteenCoils[9] && sixteenCoils[10] && sixteenCoils[11] && sixteenCoils[12] && sixteenCoils[13] && !sixteenCoils[14] && !sixteenCoils[15]);

	Served readCoils = Serve(line, server, ScriptedSeal({0x01, 0x01, 0x00, 0x00, 0x00, 0x10}));
	SIM_EXPECT((readCoils.reply == ScriptedSeal({0x01, 0x01, 0x02, 0xA5, 0x3C})));
}


bool busDown = false;


// A read of a bus that can fail. With busDown set it gives busError, which the server answers with exception 04: ExceptionOf maps any
// status other than badAddress, accessError and invalidData to ServerFailure (ModbusServer.h).
Result<uint16> ReadBus() {
	if (busDown) {
		return ResultStatus::busError;
	}
	return uint16{ 0x0304 };
}


using BusView = RegisterView<+[] {
	return RegisterViewBuilder()
		.HoldingRegisters(0x0000, Fallible(&ReadBus))
		.HoldingRegisters(0x0001, Computed(&ReadOnlyValue));
}>;


using BusServer = ModbusServer<Link, RtuFramer, BusView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


// Check 10: a failed bus read of a holding register gives exception 04, and the healthy read after it gives the value.
void TestFallibleReadGivesException04() {
	ResetState();
	busDown = true;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	BusServer server(link);

	Served failed = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((failed.reply == ScriptedSeal({0x01, 0x83, 0x04})));

	busDown = false;
	Served healthy = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((healthy.reply == ScriptedSeal({0x01, 0x03, 0x02, 0x03, 0x04})));
}


// Check 11: a range read that runs into a failed entry gives the exception alone. The view stops at the failed entry and returns its status,
// so the server sends no data bytes and no register of the request is answered with a stale value. The computed register after it is not
// read into the reply.
void TestFallibleRangeReadSendsNoStaleValues() {
	ResetState();
	busDown = true;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	BusServer server(link);

	Served range = Serve(line, server, ScriptedSeal({0x01, 0x03, 0x00, 0x00, 0x00, 0x02}));
	SIM_EXPECT((range.reply == ScriptedSeal({0x01, 0x83, 0x04})));

	std::array<uint8, 4> out{};
	SIM_EXPECT(BusView::ReadBytes(RegisterTable::Holding, 0x0000, 4, out) == ResultStatus::busError);
	busDown = false;
}


std::array<bool, 3> coilTriple{ false, false, false };
int coilTripleSets = 0;


// A coil and a discrete input whose reads can fail, and an array of three coils that is read and set through fallible functions.
Result<bool> ReadFallibleCoil() {
	if (busDown) {
		return ResultStatus::busError;
	}
	return true;
}


Result<bool> ReadFallibleInput() {
	if (busDown) {
		return ResultStatus::busError;
	}
	return true;
}


Result<std::array<bool, 3>> ReadCoilTriple() {
	if (busDown) {
		return ResultStatus::busError;
	}
	return coilTriple;
}


ResultStatus SetCoilTriple(std::array<bool, 3> value) {
	coilTripleSets++;
	coilTriple = value;
	return ResultStatus::ok;
}


using FallibleBitView = RegisterView<+[] {
	return RegisterViewBuilder()
		.Coils(0x0000, Fallible(&ReadFallibleCoil))
		.Coils(0x0010, Fallible(&ReadCoilTriple, &SetCoilTriple))
		.DiscreteInputs(0x0000, Fallible(&ReadFallibleInput));
}>;


using FallibleBitServer = ModbusServer<Link, RtuFramer, FallibleBitView, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


// Check 12: a failed read of a coil (FC01) gives exception 04; the healthy read gives the bit.
void TestFallibleCoilReadGivesException04() {
	ResetState();
	busDown = true;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	FallibleBitServer server(link);

	Served failed = Serve(line, server, ScriptedSeal({0x01, 0x01, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((failed.reply == ScriptedSeal({0x01, 0x81, 0x04})));

	busDown = false;
	Served healthy = Serve(line, server, ScriptedSeal({0x01, 0x01, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((healthy.reply == ScriptedSeal({0x01, 0x01, 0x01, 0x01})));
}


// Check 13: a failed read of a discrete input (FC02) gives exception 04; the healthy read gives the bit.
void TestFallibleDiscreteReadGivesException04() {
	ResetState();
	busDown = true;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	FallibleBitServer server(link);

	Served failed = Serve(line, server, ScriptedSeal({0x01, 0x02, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((failed.reply == ScriptedSeal({0x01, 0x82, 0x04})));

	busDown = false;
	Served healthy = Serve(line, server, ScriptedSeal({0x01, 0x02, 0x00, 0x00, 0x00, 0x01}));
	SIM_EXPECT((healthy.reply == ScriptedSeal({0x01, 0x02, 0x01, 0x01})));
}


// Check 14: a write of one coil of a fallible array (FC05) needs the live value, the part merge. With the read failing it gives exception
// 04 and no set runs. The healthy write merges the bit and calls set once.
void TestFallibleCoilPartWriteGivesException04() {
	ResetState();
	coilTriple = std::array<bool, 3>{ false, false, false };
	coilTripleSets = 0;
	busDown = true;
	FakeLine line;
	SetLine(line);
	Link link(line);
	SIM_EXPECT(link.Begin() == ResultStatus::ok);
	FallibleBitServer server(link);

	Served failed = Serve(line, server, ScriptedSeal({0x01, 0x05, 0x00, 0x11, 0xFF, 0x00}));
	SIM_EXPECT((failed.reply == ScriptedSeal({0x01, 0x85, 0x04})));
	SIM_EXPECT(coilTripleSets == 0);
	SIM_EXPECT((coilTriple == std::array<bool, 3>{ false, false, false }));

	busDown = false;
	Served healthy = Serve(line, server, ScriptedSeal({0x01, 0x05, 0x00, 0x11, 0xFF, 0x00}));
	SIM_EXPECT((healthy.reply == ScriptedSeal({0x01, 0x05, 0x00, 0x11, 0xFF, 0x00})));
	SIM_EXPECT(coilTripleSets == 1);
	SIM_EXPECT((coilTriple == std::array<bool, 3>{ false, true, false }));
}


int main() {
	TestFourRegistersAndSixteenCoilsOnTheWire();
	TestWriteSingleCoilOfABlock();
	TestWriteSingleRegisterOfABlock();
	TestWriteMultipleCoilsOfABlock();
	TestWriteMultipleRegistersOfABlock();
	TestCoilReadsReadEachEntryOnce();
	TestWideEntryIsReadOnce();
	TestReadsAnswerWithTheViewValues();
	TestReadExceptions();
	TestWriteSingleRegister();
	TestBatchWithReadOnlyEntryWritesNothing();
	TestBatchPastTheEndIsRefused();
	TestBatchWritesTheWholeRange();
	TestWriteCoilsAndSingleCoil();
	TestDisabledFunctionCodesGetException01();
	TestHoldingOnlyServerDoesNotEnableCoils();
	TestBadCrcAndOtherSlaveGetNoReply();
	TestBroadcastWritesRunWithoutReply();
	TestSetFailureGivesException04();
	TestFallibleReadGivesException04();
	TestFallibleRangeReadSendsNoStaleValues();
	TestFallibleCoilReadGivesException04();
	TestFallibleDiscreteReadGivesException04();
	TestFallibleCoilPartWriteGivesException04();
	return SimFinish("TestModbusServer");
}
