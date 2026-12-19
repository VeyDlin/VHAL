#include <VHAL.h>
#include "SimCheck.h"
#include "I2cDoubles.h"
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <vector>


// The I2C doubles are the ground the I2C links are tested on, so these tests check the order of the wire and of the callbacks, and the
// fault table of the brief, before any link is built on them.


enum class SeenKind : uint8 {
	Match,
	GotByte,
	ServedByte,
	Stop,
	Error
};


// One thing a slave saw: its kind, and its value (the isRead of a match or a stop, the byte, or the error).
struct SeenEvent {
	SeenKind kind = SeenKind::Match;
	uint8 value = 0;

	bool operator==(const SeenEvent& other) const = default;
};


SeenEvent AtMatch(bool isRead) {
	return SeenEvent{SeenKind::Match, static_cast<uint8>(isRead ? 1 : 0)};
}


SeenEvent GotByte(uint8 byte) {
	return SeenEvent{SeenKind::GotByte, byte};
}


SeenEvent ServedByte(uint8 byte) {
	return SeenEvent{SeenKind::ServedByte, byte};
}


SeenEvent AtStop(bool wasRead) {
	return SeenEvent{SeenKind::Stop, static_cast<uint8>(wasRead ? 1 : 0)};
}


SeenEvent AtError(FakeI2cError error) {
	return SeenEvent{SeenKind::Error, static_cast<uint8>(error)};
}


// What a slave's callbacks saw, in order. A read's bytes are served from nextServedByte upward, so the tests know the values. outsideInterrupt
// counts the callbacks that ran without the interrupt mark.
struct SlaveLog {
	std::vector<SeenEvent> events;
	uint8 nextServedByte = 0x10;
	uint32 outsideInterrupt = 0;
};


// What a master's callbacks saw: the completes, the errors, and the last error. outsideInterrupt counts the ends that ran without the mark.
struct EndLog {
	uint32 completes = 0;
	uint32 errors = 0;
	FakeI2cError lastError = FakeI2cError::None;
	uint32 outsideInterrupt = 0;
};


void AttachSlaveLog(FakeI2cSlavePort& slave, SlaveLog& log) {
	slave.SetOnSlaveAddressMatch([&log](bool isRead) {
		if (!simInterruptContext) {
			log.outsideInterrupt++;
		}

		log.events.push_back(AtMatch(isRead));
	});
	slave.SetOnSlaveRead([&log](uint8 data) {
		if (!simInterruptContext) {
			log.outsideInterrupt++;
		}

		log.events.push_back(GotByte(data));
	});
	slave.SetOnSlaveWrite([&log]() -> uint8 {
		if (!simInterruptContext) {
			log.outsideInterrupt++;
		}

		uint8 served = log.nextServedByte;
		log.nextServedByte++;
		log.events.push_back(ServedByte(served));
		return served;
	});
	slave.SetOnSlaveStop([&log](bool wasRead) {
		if (!simInterruptContext) {
			log.outsideInterrupt++;
		}

		log.events.push_back(AtStop(wasRead));
	});
	slave.SetOnError([&log](FakeI2cError error) {
		if (!simInterruptContext) {
			log.outsideInterrupt++;
		}

		log.events.push_back(AtError(error));
	});
}


void AttachEnds(FakeI2cMasterPort& master, EndLog& ends) {
	master.SetOnComplete([&ends]() {
		if (!simInterruptContext) {
			ends.outsideInterrupt++;
		}

		ends.completes++;
	});
	master.SetOnError([&ends](FakeI2cError error) {
		if (!simInterruptContext) {
			ends.outsideInterrupt++;
		}

		ends.errors++;
		ends.lastError = error;
	});
}


bool Same(const std::vector<SeenEvent>& actual, std::initializer_list<SeenEvent> expected) {
	return actual == std::vector<SeenEvent>(expected);
}


std::size_t CountKind(const std::vector<SeenEvent>& events, SeenKind kind) {
	std::size_t count = 0;
	for (const SeenEvent& event : events) {
		if (event.kind == kind) {
			count++;
		}
	}

	return count;
}


// A bus with one slave at 0x42, which listens, and a master on the bus. The slave's events go to log, the master's ends to ends.
struct Rig {
	FakeI2cBus bus;
	FakeI2cSlavePort slave;
	FakeI2cMasterPort master{bus};
	SlaveLog log;
	EndLog ends;

	Rig() {
		bus.AttachSlave(0x42, slave);
		AttachSlaveLog(slave, log);
		AttachEnds(master, ends);
		slave.SetSlaveListen(true);
	}
};


void TestRawWriteReachesTheSlaveInOrder() {
	Rig rig;
	std::array<uint8, 3> data = {0x03, 0xAA, 0xBB};
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 3) == ResultStatus::ok);
	SIM_EXPECT(rig.bus.Pending());
	rig.bus.Step();
	SIM_EXPECT(Same(rig.log.events, {AtMatch(false), GotByte(0x03), GotByte(0xAA), GotByte(0xBB), AtStop(false)}));
	SIM_EXPECT(rig.ends.completes == 1);
}


void TestRegisterReadHasARepeatedStart() {
	Rig rig;
	std::array<uint8, 3> buffer{};
	SIM_EXPECT(rig.master.ReadByteArrayAsync(0x42, 0x01, 1, buffer.data(), 3) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(Same(rig.log.events, {AtMatch(false), GotByte(0x01), AtMatch(true), ServedByte(0x10), ServedByte(0x11), ServedByte(0x12), AtStop(true)}));
	SIM_EXPECT(buffer[0] == 0x10);
	SIM_EXPECT(buffer[1] == 0x11);
	SIM_EXPECT(buffer[2] == 0x12);
	SIM_EXPECT(rig.ends.completes == 1);
}


void TestEndIsHeldUntilReported() {
	Rig rig;
	std::array<uint8, 1> data = {0x05};
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 1) == ResultStatus::ok);
	rig.bus.Run();
	SIM_EXPECT(rig.ends.completes == 0);
	SIM_EXPECT(rig.bus.EndHeld());
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 1) == ResultStatus::busy);
	rig.bus.ReportEnd();
	SIM_EXPECT(rig.ends.completes == 1);
	SIM_EXPECT(!rig.bus.EndHeld());
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 1) == ResultStatus::ok);
}


void TestAbsentAddressNacks() {
	Rig rig;
	std::array<uint8, 1> data = {0x01};
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x43, 0, 0, data.data(), 1) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(rig.log.events.empty());
	SIM_EXPECT(rig.ends.errors == 1);
	SIM_EXPECT(rig.ends.lastError == FakeI2cError::AcknowledgeFailure);
	SIM_EXPECT(rig.ends.completes == 0);

	rig.log.events.clear();
	rig.ends = EndLog();
	rig.slave.SetSlaveListen(false);
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 1) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(rig.log.events.empty());
	SIM_EXPECT(rig.ends.errors == 1);
	SIM_EXPECT(rig.ends.lastError == FakeI2cError::AcknowledgeFailure);
	SIM_EXPECT(rig.ends.completes == 0);
}


// One row of the fault table: the fault, whether the transfer is a register read (else a raw write of 3 bytes), what the slave sees, and
// how the master's end goes. Each row runs with afterBytes 1.
struct FaultRow {
	FakeI2cFault fault;
	bool isRead;
	std::vector<SeenEvent> expected;
	FakeI2cError expectedEnd;
};


void RunFaultRow(const FaultRow& row) {
	Rig rig;
	rig.bus.InjectFault(row.fault, 1);
	std::array<uint8, 3> writeData = {1, 2, 3};
	std::array<uint8, 3> readData{};
	ResultStatus status = ResultStatus::ok;
	if (row.isRead) {
		status = rig.master.ReadByteArrayAsync(0x42, 0x01, 1, readData.data(), 3);
	} else {
		status = rig.master.WriteByteArrayAsync(0x42, 0, 0, writeData.data(), 3);
	}

	SIM_EXPECT(status == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(rig.bus.AppliedFaults(row.fault) == (row.fault == FakeI2cFault::None ? 0U : 1U));
	SIM_EXPECT(rig.log.events == row.expected);
	if (row.expectedEnd == FakeI2cError::None) {
		SIM_EXPECT(rig.ends.completes == 1);
		SIM_EXPECT(rig.ends.errors == 0);
	} else {
		SIM_EXPECT(rig.ends.completes == 0);
		SIM_EXPECT(rig.ends.errors == 1);
		SIM_EXPECT(rig.ends.lastError == row.expectedEnd);
	}

	if (row.fault == FakeI2cFault::CorruptRead) {
		SIM_EXPECT(readData[0] == 0x10);
		SIM_EXPECT(readData[1] == 0xEE);
		SIM_EXPECT(readData[2] == 0x12);
	}

	rig.log.events.clear();
	rig.ends = EndLog();
	std::array<uint8, 1> clean = {7};
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, clean.data(), 1) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(Same(rig.log.events, {AtMatch(false), GotByte(7), AtStop(false)}));
	SIM_EXPECT(rig.ends.completes == 1);
	SIM_EXPECT(rig.ends.errors == 0);
}


void TestEachFaultAsTabled() {
	RunFaultRow(
		{
			FakeI2cFault::None,
			false,
			{AtMatch(false), GotByte(1), GotByte(2), GotByte(3), AtStop(false)},
			FakeI2cError::None
		}
	);
	RunFaultRow(
		{
			FakeI2cFault::AddressNack,
			false,
			{},
			FakeI2cError::AcknowledgeFailure
		}
	);
	RunFaultRow(
		{
			FakeI2cFault::WriteNack,
			false,
			{AtMatch(false), GotByte(1), AtStop(false)},
			FakeI2cError::AcknowledgeFailure
		}
	);
	RunFaultRow(
		{
			FakeI2cFault::WriteError,
			false,
			{AtMatch(false), GotByte(1), AtError(FakeI2cError::MisplacedStartStop)},
			FakeI2cError::MisplacedStartStop
		}
	);
	RunFaultRow(
		{
			FakeI2cFault::ReadError,
			true,
			{AtMatch(false), GotByte(1), AtMatch(true), ServedByte(0x10), AtError(FakeI2cError::MisplacedStartStop)},
			FakeI2cError::MisplacedStartStop
		}
	);
	RunFaultRow(
		{
			FakeI2cFault::ReadCutShort,
			true,
			{AtMatch(false), GotByte(1), AtMatch(true), ServedByte(0x10), AtStop(true)},
			FakeI2cError::OverUnderRun
		}
	);
	RunFaultRow(
		{
			FakeI2cFault::CorruptRead,
			true,
			{AtMatch(false), GotByte(1), AtMatch(true), ServedByte(0x10), ServedByte(0x11), ServedByte(0x12), AtStop(true)},
			FakeI2cError::None
		}
	);
}


void TestFillAheadCallsWriteBeforeTheMaster() {
	Rig rig;
	rig.slave.fillAheadBytes = 8;
	std::array<uint8, 3> buffer{};
	SIM_EXPECT(rig.master.ReadByteArrayAsync(0x42, 0x01, 1, buffer.data(), 3) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(CountKind(rig.log.events, SeenKind::ServedByte) == 8);
	SIM_EXPECT(buffer[0] == 0x10);
	SIM_EXPECT(buffer[1] == 0x11);
	SIM_EXPECT(buffer[2] == 0x12);
	SIM_EXPECT(rig.ends.completes == 1);
}


// A read fault under a write-only transfer has no read phase to hit: the transfer runs clean and the fault is not counted.
void TestFaultOfTheOtherPhaseIsNotCounted() {
	Rig rig;
	rig.bus.InjectFault(FakeI2cFault::ReadError, 1);
	std::array<uint8, 1> clean = {7};
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, clean.data(), 1) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(rig.bus.AppliedFaults(FakeI2cFault::ReadError) == 0);
	SIM_EXPECT(rig.ends.completes == 1);
	SIM_EXPECT(rig.ends.errors == 0);
}


void TestEndInsideCall() {
	Rig rig;
	rig.master.endInsideCall = true;
	std::array<uint8, 1> data = {0x09};
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 1) == ResultStatus::ok);
	SIM_EXPECT(rig.ends.completes == 1);
	SIM_EXPECT(!rig.bus.Pending());
	SIM_EXPECT(!rig.bus.EndHeld());
}


void TestCallbacksRunAsInterrupt() {
	Rig rig;
	std::array<uint8, 1> data = {0x09};
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 1) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(!rig.log.events.empty());
	SIM_EXPECT(rig.log.outsideInterrupt == 0);
	SIM_EXPECT(rig.ends.completes == 1);
	SIM_EXPECT(rig.ends.outsideInterrupt == 0);
	SIM_EXPECT(!simInterruptContext);
}


void TestRefusedStart() {
	Rig rig;
	std::array<uint8, 1> data = {0x09};
	rig.master.refuseWith = ResultStatus::noInit;
	SIM_EXPECT(rig.master.WriteByteArrayAsync(0x42, 0, 0, data.data(), 1) == ResultStatus::noInit);
	SIM_EXPECT(!rig.bus.Pending());
}


void TestTwoSlavesByAddress() {
	FakeI2cBus bus;
	FakeI2cSlavePort first;
	FakeI2cSlavePort second;
	SlaveLog firstLog;
	SlaveLog secondLog;
	bus.AttachSlave(0x42, first);
	bus.AttachSlave(0x43, second);
	AttachSlaveLog(first, firstLog);
	AttachSlaveLog(second, secondLog);
	first.SetSlaveListen(true);
	second.SetSlaveListen(true);
	FakeI2cMasterPort master(bus);
	EndLog ends;
	AttachEnds(master, ends);
	std::array<uint8, 1> data = {0x04};
	SIM_EXPECT(master.WriteByteArrayAsync(0x43, 0, 0, data.data(), 1) == ResultStatus::ok);
	bus.Step();
	SIM_EXPECT(firstLog.events.empty());
	SIM_EXPECT(Same(secondLog.events, {AtMatch(false), GotByte(0x04), AtStop(false)}));
	SIM_EXPECT(ends.completes == 1);
}


void TestScriptedSlaveServesStatusAndFrame() {
	FakeI2cBus bus;
	FakeI2cSlavePort port;
	bus.AttachSlave(0x42, port);
	ScriptedI2cSlave slave(port);
	FakeI2cMasterPort master(bus);
	EndLog ends;
	AttachEnds(master, ends);

	slave.SetStatus(0x012C, 1);
	std::array<uint8, 3> status{};
	SIM_EXPECT(master.ReadByteArrayAsync(0x42, 0x01, 1, status.data(), 3) == ResultStatus::ok);
	bus.Step();
	SIM_EXPECT(status[0] == 0x2C);
	SIM_EXPECT(status[1] == 0x01);
	SIM_EXPECT(status[2] == 0x01);

	slave.SetFrame({1, 2, 3});
	std::array<uint8, 5> frame{};
	SIM_EXPECT(master.ReadByteArrayAsync(0x42, 0x02, 1, frame.data(), 5) == ResultStatus::ok);
	bus.Step();
	SIM_EXPECT(frame[0] == 1);
	SIM_EXPECT(frame[1] == 2);
	SIM_EXPECT(frame[2] == 3);
	SIM_EXPECT(frame[3] == 0xFF);
	SIM_EXPECT(frame[4] == 0xFF);

	std::array<uint8, 2> packet = {0x03, 7};
	SIM_EXPECT(master.WriteByteArrayAsync(0x42, 0, 0, packet.data(), 2) == ResultStatus::ok);
	bus.Step();
	SIM_EXPECT(!slave.commands.empty());
	SIM_EXPECT(slave.commands.back() == 0x03);
	SIM_EXPECT(slave.packets.size() == 1);
	SIM_EXPECT(slave.packets[0].size() == 1);
	SIM_EXPECT(slave.packets[0][0] == 7);
	SIM_EXPECT(ends.completes == 3);
}


// HasCallbacks is true while any slave callback is installed, so a detach that clears only some of them is seen. The listen flags record
// whether all five were installed.
void TestHasCallbacksSeesAnyCallback() {
	FakeI2cSlavePort slave;
	SIM_EXPECT(!slave.HasCallbacks());

	SlaveLog log;
	AttachSlaveLog(slave, log);
	SIM_EXPECT(slave.HasCallbacks());
	SIM_EXPECT(slave.SetSlaveListen(true) == ResultStatus::ok);
	SIM_EXPECT(slave.callbacksAtListenOn);

	slave.SetOnSlaveAddressMatch(nullptr);
	slave.SetOnSlaveRead(nullptr);
	slave.SetOnSlaveWrite(nullptr);
	slave.SetOnSlaveStop(nullptr);
	SIM_EXPECT(slave.HasCallbacks());
	SIM_EXPECT(slave.SetSlaveListen(false) == ResultStatus::ok);
	SIM_EXPECT(!slave.callbacksAtListenOff);

	SIM_EXPECT(slave.SetSlaveListen(true) == ResultStatus::ok);
	SIM_EXPECT(!slave.callbacksAtListenOn);

	slave.SetOnError(nullptr);
	SIM_EXPECT(!slave.HasCallbacks());
}


int main() {
	TestRawWriteReachesTheSlaveInOrder();
	TestRegisterReadHasARepeatedStart();
	TestEndIsHeldUntilReported();
	TestAbsentAddressNacks();
	TestEachFaultAsTabled();
	TestFaultOfTheOtherPhaseIsNotCounted();
	TestFillAheadCallsWriteBeforeTheMaster();
	TestEndInsideCall();
	TestCallbacksRunAsInterrupt();
	TestRefusedStart();
	TestTwoSlavesByAddress();
	TestScriptedSlaveServesStatusAndFrame();
	TestHasCallbacksSeesAnyCallback();
	return SimFinish("TestVubI2cDoubles");
}
