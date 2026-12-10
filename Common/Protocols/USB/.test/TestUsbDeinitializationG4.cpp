#include <VHAL.h>
#include <Adapter/Utilities/USBTypes.h>
#include "ScriptedFsdevAdapter.h"
#include <VhalCheck.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 USB device Deinitialization() (the fsdev core, USBFsdev.h). The core soft-disconnects from the host, then resets
// the instance through its own RCC reset bit (the family's ResetPeripheral()). The register model is SimFsdevController.h, and the
// reset is counted by SimFsdevFamily.


// The G4 port needs SystemCoreClock for its delay loops (see TestAdapterRulesG4.cpp).
uint32 SystemCoreClock = 0;


namespace {


#define EXPECT(condition) VHAL_CHECK(condition)


// Starts each case from a power-up of the model and no reset yet.
void ResetCase() {
	simFsdev.Reset();
	SimFsdevFamily::resetCount = 0;
	SimFsdevFamily::pullUpAtReset = false;
}


USBDeviceAdapter::EndpointConfig BulkIn(uint8 number) {
	USBDeviceAdapter::EndpointConfig config;
	config.address = static_cast<uint8>(0x80 | number);
	config.type = USBEndpointType::Bulk;
	config.maxPacketSize = 64;
	return config;
}


// Every operation that returns a status, as the caller reaches it.
void ExpectAllOperationsRefused(ScriptedFsdevAdapter& adapter) {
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


// The call soft-disconnects first, so the pull-up is already off when the reset comes, and the reset runs once.
void TestDeinitializationDisconnectsThenResets() {
	ResetCase();
	ScriptedFsdevAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.IsConnected());

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(SimFsdevFamily::resetCount == 1);
	EXPECT(!SimFsdevFamily::pullUpAtReset);
	EXPECT(!adapter.IsConnected());
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the port back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	ScriptedFsdevAdapter adapter;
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
	ScriptedFsdevAdapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);

	std::vector<int> order;
	uint32 resetsAtBefore = 99;
	uint32 resetsAtAfter = 99;
	adapter.beforePeripheryDeinitialization = [&order, &resetsAtBefore]() -> ResultStatus {
		order.push_back(1);
		resetsAtBefore = SimFsdevFamily::resetCount;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&order, &resetsAtAfter]() -> ResultStatus {
		order.push_back(3);
		resetsAtAfter = SimFsdevFamily::resetCount;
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
	ScriptedFsdevAdapter adapter;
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
	EXPECT(SimFsdevFamily::resetCount == 0);
	EXPECT(afterCount == 0);
	EXPECT(adapter.IsConnected());
	EXPECT(adapter.OpenEndpoint(BulkIn(1)) == ResultStatus::ok);
}


// The G4 port has no high-speed PHY: highSpeed is refused with notSupported before anything is stored or applied, so the parameters keep
// their default and the port is not connected, and the default parameters still initialize it.
void TestHighSpeedIsNotSupported() {
	ResetCase();
	ScriptedFsdevAdapter adapter;
	USBDeviceAdapter::Parameters parameters;
	parameters.highSpeed = true;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::notSupported);
	EXPECT(!adapter.GetParameters().highSpeed);
	EXPECT(!adapter.IsConnected());
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
}


}


int main() {
	TestHighSpeedIsNotSupported();
	TestDeinitializationDisconnectsThenResets();
	TestOperationsRefusedUntilSetParameters();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();

	return VhalCheck::Finish("TestUsbDeinitializationG4");
}
