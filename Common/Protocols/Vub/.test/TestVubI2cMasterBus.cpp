#include <VHAL.h>
#include "SimCheck.h"
#include "I2cDoubles.h"
#include <Protocols/Vub/Link/I2cMasterBus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>


// The bus over the fake master port, with a scripted slave at 0x42 on the fake bus. The owners are small structs that count their
// completions and keep the last Error. A transfer runs when the test calls bus.Step(), or inside the start when the port's endInsideCall is set.


constexpr uint8 slaveAddress = 0x42;


struct Owner {
	uint32 completions = 0;
	FakeI2cError lastError = FakeI2cError::None;
};


void OnCompleted(void* owner, FakeI2cError error) {
	Owner* record = static_cast<Owner*>(owner);
	record->completions++;
	record->lastError = error;
}


using MasterBus = Vub::I2cMasterBus<FakeI2cMasterPort>;
using HoldGuard = MasterBus::HoldGuard;


// The bus and the owner the wait hooks act on, set by the test that uses them. The hooks count their calls.
MasterBus* activeMaster = nullptr;
FakeI2cBus* activeFakeBus = nullptr;
Owner* activeOwner = nullptr;
uint32 hookCalls = 0;


// A wait's delay hook: the clock moves by the delay and the call is counted.
bool AdvanceOneMs(uint32 delay) {
	System::tickLow = System::tickLow + delay;
	hookCalls++;
	return true;
}


// A wait's delay hook that steps the fake bus, so the transfer that the wait waits for ends.
bool StepTheBus(uint32 delay) {
	System::tickLow = System::tickLow + delay;
	hookCalls++;
	activeFakeBus->Step();
	return true;
}


// A wait's delay hook that marks the bus stuck while the hold waits, on the first call.
bool MarkStuckOnFirstWait(uint32 delay) {
	System::tickLow = System::tickLow + delay;
	hookCalls++;
	if (hookCalls == 1U) {
		activeMaster->MarkStuck(activeOwner);
	}

	return true;
}


// The owner of a restarting transfer: its completion starts a write at once, the way a link does, and keeps the result.
Owner restartOwner;
ResultStatus restartResult = ResultStatus::ok;
std::array<uint8, 4> restartBytes{1, 2, 3, 4};


void RestartOnCompleted(void* owner, FakeI2cError error) {
	Owner* record = static_cast<Owner*>(owner);
	record->completions++;
	record->lastError = error;
	restartResult = activeMaster->StartWrite(&restartOwner, &OnCompleted, slaveAddress, restartBytes.data(), 4U);
}


// The bus, a slave at slaveAddress with the scripted registers, and the master port with its bus. The members are built in this order.
struct BusRig {
	FakeI2cBus bus;
	FakeI2cSlavePort slavePort;
	ScriptedI2cSlave slave{slavePort};
	FakeI2cMasterPort port{bus};
	Vub::I2cMasterBus<FakeI2cMasterPort> masterBus{port};


	BusRig() {
		bus.AttachSlave(slaveAddress, slavePort);
	}
};


// Installs the callbacks when the bus is made, and clears them when it goes.
void TestInstallsAndClearsCallbacks() {
	FakeI2cBus bus;
	FakeI2cMasterPort port(bus);
	{
		Vub::I2cMasterBus<FakeI2cMasterPort> masterBus(port);
		SIM_EXPECT(port.HasOnComplete());
		SIM_EXPECT(port.HasOnError());
	}

	SIM_EXPECT(!port.HasOnComplete());
	SIM_EXPECT(!port.HasOnError());
}


// A's read is running, so B's write is busy; once the transfer has ended, B's start is ok.
void TestOneTransferAtATime() {
	BusRig rig;
	Owner first;
	Owner second;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::busy);

	rig.bus.Step();
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
}


// The end goes to the owner that started the transfer, once. A NACK reaches the owner as AcknowledgeFailure.
void TestEndGoesToTheOwner() {
	BusRig rig;
	Owner first;
	Owner second;
	std::array<uint8, 3> data{};

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(first.completions == 1U);
	SIM_EXPECT(first.lastError == FakeI2cError::None);
	SIM_EXPECT(second.completions == 0U);

	rig.bus.InjectFault(FakeI2cFault::AddressNack);
	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(first.completions == 2U);
	SIM_EXPECT(first.lastError == FakeI2cError::AcknowledgeFailure);
	SIM_EXPECT(second.completions == 0U);
}


// A write is a raw write with addressSize 0; a read is a register read with the command as the register and addressSize 1.
void TestArgumentsReachThePort() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 4> bytes{1, 2, 3, 4};
	std::array<uint8, 3> data{};

	SIM_EXPECT(rig.masterBus.StartWrite(&owner, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
	SIM_EXPECT(rig.port.lastDevice == slaveAddress);
	SIM_EXPECT(rig.port.lastAddressSize == 0);
	SIM_EXPECT(rig.port.lastSize == 4U);
	SIM_EXPECT(!rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastWritten.size() == 4U);

	rig.bus.Step();
	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	SIM_EXPECT(rig.port.lastAddressSize == 1);
	SIM_EXPECT(rig.port.lastSize == 3U);
	SIM_EXPECT(rig.port.lastWasRead);
}


// The port ends the transfer inside its start call. The claim is already set, so the completion finds its owner, and the bus is free when
// the start returns.
void TestClaimIsSetBeforeThePortCall() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};
	rig.port.endInsideCall = true;

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	SIM_EXPECT(owner.completions == 1U);
	SIM_EXPECT(!rig.masterBus.Busy());
}


// A refused start returns its status and releases the claim, so the next start goes through.
void TestRefusedStartReleasesTheClaim() {
	BusRig rig;
	Owner owner;
	Owner other;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};

	rig.port.refuseWith = ResultStatus::noInit;
	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::noInit);
	SIM_EXPECT(!rig.masterBus.Busy());

	rig.port.refuseWith = ResultStatus::ok;
	SIM_EXPECT(rig.masterBus.StartWrite(&other, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
}


// A second end, with the claim already released, is ignored: the owner hears nothing more.
void TestSecondEndIsIgnored() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.bus.Step();
	SIM_EXPECT(owner.completions == 1U);

	rig.port.RaiseError(FakeI2cError::Busy);
	SIM_EXPECT(owner.completions == 1U);
	SIM_EXPECT(owner.lastError == FakeI2cError::None);
}


// A stuck bus refuses starts and keeps its transfer. The late end frees it, and calls no completion.
void TestStuckBus() {
	BusRig rig;
	Owner first;
	Owner second;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.masterBus.MarkStuck(&first);
	SIM_EXPECT(rig.masterBus.IsStuck());
	SIM_EXPECT(rig.masterBus.Busy());
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::busy);

	rig.bus.Step();
	SIM_EXPECT(first.completions == 0U);
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
}


// Recovered frees a stuck bus. The port still holds the stuck transfer until its end, so the test lets that end come first, as a reset
// port's end would: the bus has no claim to give it to, and it calls no completion.
void TestRecovered() {
	BusRig rig;
	Owner first;
	Owner second;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.masterBus.MarkStuck(&first);
	rig.masterBus.Recovered();
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(!rig.masterBus.Busy());

	rig.bus.Step();
	SIM_EXPECT(first.completions == 0U);
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
}


// Only the owner that holds the claim can mark the bus stuck.
void TestMarkStuckByAnotherOwnerIsIgnored() {
	BusRig rig;
	Owner first;
	Owner second;
	std::array<uint8, 3> data{};

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.masterBus.MarkStuck(&second);
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(rig.masterBus.Busy());

	rig.bus.Step();
	SIM_EXPECT(first.completions == 1U);
}


// An abandoned transfer marks the bus stuck while it runs, so the links on it see busy, and the end is dropped: the owner that left gets
// nothing. The late end frees the bus.
void TestAbandonedTransferEndIsDropped() {
	BusRig rig;
	Owner first;
	std::array<uint8, 3> data{};

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.masterBus.Abandon(&first);
	SIM_EXPECT(rig.masterBus.IsStuck());
	SIM_EXPECT(rig.masterBus.Busy());

	rig.bus.Step();
	SIM_EXPECT(first.completions == 0U);
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(!rig.masterBus.Busy());
}


// MarkStuck and Abandon return true only when the owner holds the claim. Another owner gets false and changes nothing; the owner gets true
// once, and false after its end has come (the claim is gone).
void TestMarkStuckAndAbandonReportTheClaim() {
	BusRig rig;
	Owner owner;
	Owner other;
	std::array<uint8, 3> data{};

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	SIM_EXPECT(!rig.masterBus.MarkStuck(&other));
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(rig.masterBus.MarkStuck(&owner));
	SIM_EXPECT(!rig.masterBus.MarkStuck(&owner));
	SIM_EXPECT(rig.masterBus.IsStuck());

	rig.bus.Step();
	SIM_EXPECT(!rig.masterBus.Busy());
	SIM_EXPECT(!rig.masterBus.MarkStuck(&owner));

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	SIM_EXPECT(!rig.masterBus.Abandon(&other));
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(rig.masterBus.Abandon(&owner));
	SIM_EXPECT(rig.masterBus.IsStuck());
	rig.bus.Step();
	SIM_EXPECT(!rig.masterBus.Busy());
	SIM_EXPECT(!rig.masterBus.Abandon(&owner));
}


// A hold on a free bus is true at once: the bus is busy while the hold lives, and free after it.
void TestHoldOnAFreeBus() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};
	hookCalls = 0;
	System::rtosDelayMsHandle = &AdvanceOneMs;

	{
		HoldGuard hold = rig.masterBus.Hold(20U);
		SIM_EXPECT(hold);
		SIM_EXPECT(rig.masterBus.Busy());
		SIM_EXPECT(rig.masterBus.StartWrite(&owner, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::busy);
		SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::busy);
	}

	System::rtosDelayMsHandle = nullptr;
	SIM_EXPECT(hookCalls == 0U);
	SIM_EXPECT(!rig.masterBus.Busy());
	SIM_EXPECT(rig.masterBus.StartWrite(&owner, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
}


// The hold waits for the running transfer: the wait steps the bus, the transfer ends, and the hold is taken. The owner's completion came
// once, before the hold returned.
void TestHoldWaitsForTheRunningTransfer() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};
	activeFakeBus = &rig.bus;
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	System::rtosDelayMsHandle = &StepTheBus;
	HoldGuard hold = rig.masterBus.Hold(100U);
	System::rtosDelayMsHandle = nullptr;

	SIM_EXPECT(hold);
	SIM_EXPECT(hookCalls == 1U);
	SIM_EXPECT(owner.completions == 1U);
	SIM_EXPECT(owner.lastError == FakeI2cError::None);
	SIM_EXPECT(rig.masterBus.StartWrite(&owner, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::busy);
}


// The transfer never ends: the hold returns empty after its 20 ms, and the claim of the transfer is untouched. The transfer's end still
// reaches its owner.
void TestHoldTimesOut() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	System::rtosDelayMsHandle = &AdvanceOneMs;
	HoldGuard hold = rig.masterBus.Hold(20U);
	System::rtosDelayMsHandle = nullptr;

	SIM_EXPECT(!hold);
	SIM_EXPECT(hookCalls == 20U);
	SIM_EXPECT(rig.masterBus.Busy());
	SIM_EXPECT(!rig.masterBus.IsStuck());

	rig.bus.Step();
	SIM_EXPECT(owner.completions == 1U);
	SIM_EXPECT(!rig.masterBus.Busy());
}


// A hold with a timeout of zero is empty at once on a claimed bus: the wait is not run, so the hook is not called.
void TestHoldWithTimeoutZero() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	System::rtosDelayMsHandle = &AdvanceOneMs;
	HoldGuard hold = rig.masterBus.Hold(0U);
	System::rtosDelayMsHandle = nullptr;

	SIM_EXPECT(!hold);
	SIM_EXPECT(hookCalls == 0U);
	SIM_EXPECT(rig.masterBus.Busy());
}


// The running transfer's completion starts a write at once. The waiting hold blocks that start, which returns busy and never reaches the
// port, and the hold is then taken.
void TestWaitingHoldBlocksNewStarts() {
	BusRig rig;
	Owner first;
	std::array<uint8, 3> data{};
	activeMaster = &rig.masterBus;
	activeFakeBus = &rig.bus;
	restartResult = ResultStatus::ok;
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&first, &RestartOnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	System::rtosDelayMsHandle = &StepTheBus;
	HoldGuard hold = rig.masterBus.Hold(100U);
	System::rtosDelayMsHandle = nullptr;

	SIM_EXPECT(hold);
	SIM_EXPECT(first.completions == 1U);
	SIM_EXPECT(restartResult == ResultStatus::busy);
	SIM_EXPECT(rig.bus.transfers == 1U);
}


// After a hold has timed out, its waiter is no longer counted: once the running transfer ends, a start on the free bus is ok.
void TestTimedOutHoldUnblocksStarts() {
	BusRig rig;
	Owner first;
	Owner second;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	System::rtosDelayMsHandle = &AdvanceOneMs;
	HoldGuard hold = rig.masterBus.Hold(5U);
	System::rtosDelayMsHandle = nullptr;
	SIM_EXPECT(!hold);

	rig.bus.Step();
	SIM_EXPECT(first.completions == 1U);
	SIM_EXPECT(!rig.masterBus.Busy());
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
}


// A stale end that arrives while a hold is kept does not end the hold: the bus stays busy and the start returns busy. The owner of the stale
// transfer gets no completion.
void TestLateEndKeepsTheHold() {
	BusRig rig;
	Owner first;
	Owner second;
	std::array<uint8, 3> data{};
	std::array<uint8, 4> bytes{1, 2, 3, 4};

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.masterBus.MarkStuck(&first);
	rig.masterBus.Recovered();
	HoldGuard hold = rig.masterBus.Hold(20U);
	SIM_EXPECT(hold);

	rig.bus.Step();
	SIM_EXPECT(first.completions == 0U);
	SIM_EXPECT(hold);
	SIM_EXPECT(rig.masterBus.Busy());
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::busy);
}


// A hold on a stuck bus is empty at once, and the wait's hook is not called.
void TestHoldOnAStuckBus() {
	BusRig rig;
	Owner first;
	std::array<uint8, 3> data{};
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&first, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	rig.masterBus.MarkStuck(&first);
	System::rtosDelayMsHandle = &AdvanceOneMs;
	HoldGuard hold = rig.masterBus.Hold(20U);
	System::rtosDelayMsHandle = nullptr;

	SIM_EXPECT(!hold);
	SIM_EXPECT(hookCalls == 0U);
	SIM_EXPECT(rig.masterBus.IsStuck());
}


// The bus becomes stuck while a hold waits: the hold gives up at once, before its timeout.
void TestBusBecomesStuckWhileAHoldWaits() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};
	activeMaster = &rig.masterBus;
	activeOwner = &owner;
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	System::rtosDelayMsHandle = &MarkStuckOnFirstWait;
	HoldGuard hold = rig.masterBus.Hold(100U);
	System::rtosDelayMsHandle = nullptr;

	SIM_EXPECT(!hold);
	SIM_EXPECT(hookCalls == 1U);
	SIM_EXPECT(rig.masterBus.IsStuck());

	// The give-up must not leave the hold counted as waiting: once the stuck bus is recovered and its old end has come, a start is ok.
	rig.masterBus.Recovered();
	rig.bus.Step();
	Owner second;
	std::array<uint8, 4> bytes{1, 2, 3, 4};
	SIM_EXPECT(rig.masterBus.StartWrite(&second, &OnCompleted, slaveAddress, bytes.data(), 4U) == ResultStatus::ok);
}


// In an interrupt the hold is empty before any wait, even on a claimed bus, and the claim is untouched.
void TestHoldInAnInterrupt() {
	BusRig rig;
	Owner owner;
	std::array<uint8, 3> data{};
	hookCalls = 0;

	SIM_EXPECT(rig.masterBus.StartRead(&owner, &OnCompleted, slaveAddress, 0x01, data.data(), 3U) == ResultStatus::ok);
	System::rtosDelayMsHandle = &AdvanceOneMs;
	{
		FakeI2cInterruptScope interrupt;
		HoldGuard hold = rig.masterBus.Hold(20U);
		SIM_EXPECT(!hold);
	}

	System::rtosDelayMsHandle = nullptr;
	SIM_EXPECT(hookCalls == 0U);
	SIM_EXPECT(rig.masterBus.Busy());
	rig.bus.Step();
	SIM_EXPECT(owner.completions == 1U);
}


// A second hold waits out its own timeout while the first is kept, and is empty. Once the first is released, a third hold is taken.
void TestSecondHold() {
	BusRig rig;
	hookCalls = 0;

	HoldGuard first = rig.masterBus.Hold(20U);
	SIM_EXPECT(first);
	System::rtosDelayMsHandle = &AdvanceOneMs;
	HoldGuard second = rig.masterBus.Hold(20U);
	SIM_EXPECT(!second);
	SIM_EXPECT(hookCalls == 20U);

	first.Release();
	HoldGuard third = rig.masterBus.Hold(20U);
	System::rtosDelayMsHandle = nullptr;
	SIM_EXPECT(third);
}


// A moved-from guard releases nothing when it ends. Move assignment releases the hold the target had, and takes the source's. Release
// twice is one release: the second call does not end a hold that was taken after the first.
void TestGuardMoves() {
	BusRig from;
	BusRig to;
	HoldGuard kept;

	{
		HoldGuard taken = from.masterBus.Hold(20U);
		SIM_EXPECT(taken);
		kept = std::move(taken);
		SIM_EXPECT(!taken);
	}

	SIM_EXPECT(from.masterBus.Busy());
	SIM_EXPECT(kept);

	{
		HoldGuard other = to.masterBus.Hold(20U);
		SIM_EXPECT(other);
		kept = std::move(other);
		SIM_EXPECT(!from.masterBus.Busy());
		SIM_EXPECT(to.masterBus.Busy());
	}

	SIM_EXPECT(to.masterBus.Busy());
	kept.Release();
	SIM_EXPECT(!to.masterBus.Busy());

	HoldGuard again = to.masterBus.Hold(0U);
	SIM_EXPECT(again);
	kept.Release();
	SIM_EXPECT(to.masterBus.Busy());
}


int main() {
	TestInstallsAndClearsCallbacks();
	TestOneTransferAtATime();
	TestEndGoesToTheOwner();
	TestArgumentsReachThePort();
	TestClaimIsSetBeforeThePortCall();
	TestRefusedStartReleasesTheClaim();
	TestSecondEndIsIgnored();
	TestStuckBus();
	TestRecovered();
	TestMarkStuckByAnotherOwnerIsIgnored();
	TestAbandonedTransferEndIsDropped();
	TestMarkStuckAndAbandonReportTheClaim();
	TestHoldOnAFreeBus();
	TestHoldWaitsForTheRunningTransfer();
	TestHoldTimesOut();
	TestHoldWithTimeoutZero();
	TestWaitingHoldBlocksNewStarts();
	TestTimedOutHoldUnblocksStarts();
	TestLateEndKeepsTheHold();
	TestHoldOnAStuckBus();
	TestBusBecomesStuckWhileAHoldWaits();
	TestHoldInAnInterrupt();
	TestSecondHold();
	TestGuardMoves();
	return SimFinish("TestVubI2cMasterBus");
}
