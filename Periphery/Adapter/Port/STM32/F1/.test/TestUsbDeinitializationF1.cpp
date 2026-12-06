#include <VHAL.h>
#include "ScriptedF1Adapter.h"
#include <Protocols/USB/.test/AdapterHelpers.h>
#include <vector>


// Host tests of the F1 USB device Deinitialization(). The F1 has no D+ pull-up of its own, so the BSP's before-hook switches it off
// first; the port then detaches its endpoints, as Disconnect() does, and resets the instance through its own RCC reset bit. The
// test records the order of the before-hook and the reset, and reads the port's state inside the reset.


// The WaitMicroseconds() of the port multiplies SystemCoreClock. Zero makes its delay loops empty on the PC.
uint32 SystemCoreClock = 0;


namespace {


// The events of one call, in order: the before-hook is 0 and the reset is 1.
constexpr int PullUpEvent = 0;
constexpr int ResetEvent = 1;


std::vector<int> events;
bool connectedAtReset = true;


// The BSP's state of the clocks before each test: the USB clock on, the CAN1 clock off.
void ResetCase() {
	SimFsdevF1Family::usbClockEnabled = true;
	SimFsdevF1Family::canClockEnabled = false;
	SimFsdevF1Family::resetCount = 0;
	SimFsdevF1Family::onReset = nullptr;
	events.clear();
	connectedAtReset = true;
}


// The adapter set up and connected, with the endpoints 0x81 (IN) and 0x01 (OUT) open.
void StartDevice(ScriptedF1Adapter& sim) {
	USBDeviceAdapter::Parameters parameters;
	SIM_EXPECT_EQ(sim.SetParameters(parameters), ResultStatus::ok);
	AdapterRules::ExpectConnected(sim);
	sim.InjectBusReset();
	SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::Bulk(0x81, 64)), ResultStatus::ok);
	SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::Bulk(0x01, 64)), ResultStatus::ok);
}


// The BSP's before-hook switches the pull-up off, and the port's reset runs after it, with the device already detached.
void TestPullUpBeforeDetachAndResetAfter() {
	ResetCase();
	ScriptedF1Adapter sim;
	StartDevice(sim);
	SimFsdevF1Family::onReset = [&sim] () {
		events.push_back(ResetEvent);
		connectedAtReset = sim.IsConnected();
	};
	sim.beforePeripheryDeinitialization = [] () -> ResultStatus {
		events.push_back(PullUpEvent);
		return ResultStatus::ok;
	};

	SIM_EXPECT_EQ(sim.Deinitialization(), ResultStatus::ok);

	SIM_EXPECT(events.size() == 2 && events[0] == PullUpEvent && events[1] == ResetEvent);
	SIM_EXPECT(!connectedAtReset);
	SIM_EXPECT_EQ(SimFsdevF1Family::resetCount, 1U);
	SIM_EXPECT(!sim.IsConnected());
	SimFsdevF1Family::onReset = nullptr;
}


// A before-hook that fails stops the call with the device still connected and no reset.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	ScriptedF1Adapter sim;
	StartDevice(sim);
	ResultStatus beforeResult = ResultStatus::error;
	int afterCount = 0;
	sim.beforePeripheryDeinitialization = [&beforeResult] () -> ResultStatus {
		return beforeResult;
	};
	sim.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	SIM_EXPECT_EQ(sim.Deinitialization(), ResultStatus::error);
	SIM_EXPECT_EQ(SimFsdevF1Family::resetCount, 0U);
	SIM_EXPECT(sim.IsConnected());
	SIM_EXPECT_EQ(afterCount, 0);

	beforeResult = ResultStatus::ok;
	SIM_EXPECT_EQ(sim.Deinitialization(), ResultStatus::ok);
	SIM_EXPECT_EQ(afterCount, 1);
	SimFsdevF1Family::onReset = nullptr;
}


// Without the USB clock the registers cannot be written, so the call returns notReady and nothing is reset.
void TestClockOffChangesNothing() {
	ResetCase();
	ScriptedF1Adapter sim;
	StartDevice(sim);

	SimFsdevF1Family::usbClockEnabled = false;
	SIM_EXPECT_EQ(sim.Deinitialization(), ResultStatus::notReady);
	SIM_EXPECT_EQ(SimFsdevF1Family::resetCount, 0U);
	SIM_EXPECT(sim.IsConnected());

	SimFsdevF1Family::usbClockEnabled = true;
	SIM_EXPECT_EQ(sim.Deinitialization(), ResultStatus::ok);
	SimFsdevF1Family::onReset = nullptr;
}


// After the call, the operations that return a status return noInit and do not reset or connect the device.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetCase();
	ScriptedF1Adapter sim;
	StartDevice(sim);
	SIM_EXPECT_EQ(sim.Deinitialization(), ResultStatus::ok);
	SimFsdevF1Family::onReset = nullptr;

	uint8 payload[2] = {0x11, 0x22};
	USBDeviceAdapter::EndpointConfig config = AdapterRules::Bulk(0x82, 64);
	SIM_EXPECT_EQ(sim.Connect(), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.Disconnect(), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.SetHighestEndpointNumber(3), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.SetAddress(5), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.OpenEndpoint(config), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.CloseEndpoint(0x81), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.StartInTransfer(0x81, std::span<const uint8>(payload, 2), false), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.StartOutTransfer(0x01, std::span<uint8>(payload, 2)), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.Stall(0x81), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.ClearStall(0x81), ResultStatus::noInit);
	SIM_EXPECT_EQ(sim.RemoteWakeup(), ResultStatus::noInit);

	SIM_EXPECT_EQ(SimFsdevF1Family::resetCount, 1U);
	SIM_EXPECT(!sim.IsConnected());
}


// SetParameters() brings the device back: it is configured, connected and its endpoints open again.
void TestSetParametersRestoresOperations() {
	ResetCase();
	ScriptedF1Adapter sim;
	StartDevice(sim);
	SIM_EXPECT_EQ(sim.Deinitialization(), ResultStatus::ok);
	SimFsdevF1Family::onReset = nullptr;

	StartDevice(sim);
	SIM_EXPECT(sim.IsConnected());
	SIM_EXPECT_EQ(sim.OpenEndpoint(AdapterRules::Bulk(0x82, 64)), ResultStatus::ok);
}


// The destructor of an initialized adapter deinitializes it, and a never-initialized adapter's destructor does nothing.
void TestDestructorDeinitializesOnlyInitializedAdapter() {
	ResetCase();
	int afterCount = 0;
	{
		ScriptedF1Adapter sim;
		StartDevice(sim);
		sim.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};
	}
	SIM_EXPECT_EQ(SimFsdevF1Family::resetCount, 1U);
	SIM_EXPECT_EQ(afterCount, 1);

	SimFsdevF1Family::resetCount = 0;
	{
		ScriptedF1Adapter neverInitialized;
		neverInitialized.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};
	}
	SIM_EXPECT_EQ(SimFsdevF1Family::resetCount, 0U);
	SIM_EXPECT_EQ(afterCount, 1);
	SimFsdevF1Family::onReset = nullptr;
}


}


int main() {
	TestPullUpBeforeDetachAndResetAfter();
	TestFailingBeforeHookChangesNothing();
	TestClockOffChangesNothing();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorDeinitializesOnlyInitializedAdapter();

	return SimTest::Finish("TestUsbDeinitializationF1");
}
