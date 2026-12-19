#include <VHAL.h>
#include "SimCheck.h"
#include "I2cDoubles.h"
#include <Protocols/Vub/Link/I2cMasterBus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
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
	return SimFinish("TestVubI2cMasterBus");
}
