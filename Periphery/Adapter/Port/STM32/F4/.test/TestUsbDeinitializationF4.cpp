#include <VHAL.h>
#include "SimOtgFsAdapter.h"
#include <VhalCheck.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 USB device Deinitialization(). The core soft-disconnects from the host, then resets the instance through its
// own RCC reset bit (the family's ResetPeripheral()). The register model is in shim/SimOtgFsController.h, and the family hooks that
// count the reset are in SimOtgFsAdapter.h.


namespace {


#define EXPECT(condition) VHAL_CHECK(condition)


// Starts each case from a power-up of the model and no reset yet.
void ResetCase() {
	SimOtgFsController::Current().Reset();
	SimOtgFsFamily::resetCount = 0;
	SimOtgFsFamily::disconnectedAtReset = false;
}


USBDeviceAdapter::EndpointConfig BulkIn(uint8 number) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = static_cast<uint8>(0x80 | number);
	config.type = USBEndpointType::Bulk;
	config.maxPacketSize = 64;
	return config;
}


// Every operation that returns a status, as the caller reaches it.
void ExpectAllOperationsRefused(SimOtgFsAdapter& adapter) {
	uint8 data[4] = { 0, 0, 0, 0 };
	std::span<const uint8> constData(data, 4);
	std::span<uint8> mutableData(data, 4);

	EXPECT(adapter.SetHighestEndpointNumber(2) == ResultStatus::noInit);
	EXPECT(adapter.Connect() == ResultStatus::noInit);
	EXPECT(adapter.Disconnect() == ResultStatus::noInit);
	EXPECT(adapter.SetAddress(5) == ResultStatus::noInit);
	EXPECT(adapter.OpenEndpoint(BulkIn(1)) == ResultStatus::noInit);
	EXPECT(adapter.CloseEndpoint(0x81) == ResultStatus::noInit);
	EXPECT(adapter.StartInTransfer(0x81, constData, false) == ResultStatus::noInit);
	EXPECT(adapter.StartOutTransfer(0x01, mutableData) == ResultStatus::noInit);
	EXPECT(adapter.Stall(0x81) == ResultStatus::noInit);
	EXPECT(adapter.ClearStall(0x81) == ResultStatus::noInit);
	EXPECT(adapter.RemoteWakeup() == ResultStatus::noInit);
}


// The call soft-disconnects first, so the soft disconnect bit is set when the reset comes, and the reset runs once.
void TestDeinitializationDisconnectsThenResets() {
	ResetCase();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.IsConnected());

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(SimOtgFsFamily::resetCount == 1);
	EXPECT(SimOtgFsFamily::disconnectedAtReset);
	EXPECT(!adapter.IsConnected());
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the port back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(adapter);

	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.OpenEndpoint(BulkIn(1)) == ResultStatus::ok);
	EXPECT(adapter.IsConnected());
}


// The hooks run in order: the before-hook first, with the instance not yet reset, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);

	std::vector<int> order;
	uint32 resetsAtBefore = 99;
	uint32 resetsAtAfter = 99;
	adapter.beforePeripheryDeinitialization = [&order, &resetsAtBefore]() -> ResultStatus {
		order.push_back(1);
		resetsAtBefore = SimOtgFsFamily::resetCount;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&order, &resetsAtAfter]() -> ResultStatus {
		order.push_back(3);
		resetsAtAfter = SimOtgFsFamily::resetCount;
		return ResultStatus::ok;
	};

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(resetsAtBefore == 0);
	EXPECT(resetsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the host is not disconnected, and the port still works.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	SimOtgFsAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);

	int afterCount = 0;
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	adapter.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT(SimOtgFsFamily::resetCount == 0);
	EXPECT(afterCount == 0);
	EXPECT(adapter.IsConnected());
	EXPECT(adapter.OpenEndpoint(BulkIn(1)) == ResultStatus::ok);
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets the instance. After an
// explicit Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetCase();
	{
		SimOtgFsAdapter neverInitialized;
	}
	EXPECT(SimOtgFsFamily::resetCount == 0);

	{
		SimOtgFsAdapter initialized;
		EXPECT(initialized.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	}
	EXPECT(SimOtgFsFamily::resetCount == 1);

	SimOtgFsFamily::resetCount = 0;
	{
		SimOtgFsAdapter deinitialized;
		EXPECT(deinitialized.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		SimOtgFsFamily::resetCount = 0;
	}
	EXPECT(SimOtgFsFamily::resetCount == 0);
}


}


void RunCase(void (*testCase)(), const char* name) {
	testCase();
	const SimOtgFsController& sim = SimOtgFsController::Current();
	if (sim.errorCount != 0) {
		std::fprintf(stderr, "%s: the register model counted %u rule errors, the first: %s\n", name, static_cast<unsigned>(sim.errorCount), sim.firstError);
		VhalCheck::ExpectTrue(false, __FILE__, __LINE__, name);
	}
}


int main() {
	RunCase(TestDeinitializationDisconnectsThenResets, "TestDeinitializationDisconnectsThenResets");
	RunCase(TestOperationsRefusedUntilSetParameters, "TestOperationsRefusedUntilSetParameters");
	RunCase(TestHooksRunAroundThePortPart, "TestHooksRunAroundThePortPart");
	RunCase(TestFailingBeforeHookChangesNothing, "TestFailingBeforeHookChangesNothing");
	RunCase(TestDestructorTurnsOwnPeripheryOff, "TestDestructorTurnsOwnPeripheryOff");
	return VhalCheck::Finish("TestUsbDeinitializationF4");
}
