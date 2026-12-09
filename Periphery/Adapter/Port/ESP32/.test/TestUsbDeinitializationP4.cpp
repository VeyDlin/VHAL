#include <SimTick.h>
#include "SimDwc2P4Adapter.h"
#include <VhalCheck.h>
#include <cstdio>
#include <string>
#include <vector>


// Host tests of the ESP32-P4 USB device adapter's Deinitialization(). The order is the contract's: the before-hook, then the core's
// soft disconnect, then the interrupt is freed, then the PHY is deleted, then the state changes, then the after-hook. The register
// model is in shim/SimDwc2P4Controller.h, and the IDF calls are the stubs of shim/esp_private/usb_phy.h and shim/esp_intr_alloc.h.


namespace {


#define EXPECT(condition) VHAL_CHECK(condition)
#define EXPECT_EQ(actual, expected) VHAL_CHECK_EQ(actual, expected)


// Starts each case from a power-up of the model, the stubs and the family's PHY handle.
void ResetCase() {
	SimDwc2P4Controller::Current().Reset();
	SimDwc2P4Family::phyHandle = nullptr;
	espStubCallLog.clear();
	espStubFailCall.clear();
	usbPhyLastCreated = nullptr;
	usbPhyLastDeleted = nullptr;
	espIntrLastCreated = nullptr;
	espIntrLastFreed = nullptr;
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (espStubCallLog.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (espStubCallLog[i] != expected[i]) {
			return false;
		}
	}

	return true;
}


// The disconnect comes before the release, so the soft disconnect bit is set when the interrupt is freed and the PHY deleted.
void TestDeinitializationOrder() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		EspStubLog("hook:before");
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = []() -> ResultStatus {
		EspStubLog("hook:after");
		return ResultStatus::ok;
	};
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	espStubCallLog.clear();
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(CallsAre({ "hook:before", "esp_intr_free", "usb_del_phy", "hook:after" }));
	EXPECT(espIntrLastFreed == espIntrLastCreated);
	EXPECT(usbPhyLastDeleted == usbPhyLastCreated);
	EXPECT(SimDwc2P4Family::phyHandle == nullptr);
	EXPECT(!adapter.IsConnected());
	EXPECT((sim.Peek(SimDwc2P4Register::Dctl) & SimDwc2P4Bit::DctlSdis) != 0);
	EXPECT_EQ(sim.errorCount, 0);
}


// A failing interrupt free returns an error and keeps the PHY and the interrupt. A second call finishes the work.
void TestDeinitializationFailureKeepsResources() {
	ResetCase();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	espStubFailCall = "esp_intr_free";
	EXPECT(adapter.Deinitialization() == ResultStatus::unknownError);
	EXPECT(usbPhyLastDeleted == nullptr);
	EXPECT(SimDwc2P4Family::phyHandle != nullptr);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(usbPhyLastDeleted == usbPhyLastCreated);
	EXPECT(espIntrLastFreed == espIntrLastCreated);
	EXPECT(SimDwc2P4Family::phyHandle == nullptr);
}


// A failing PHY delete keeps the PHY handle, and the second call deletes it.
void TestPhyDeleteFailureKeepsThePhy() {
	ResetCase();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	espStubFailCall = "usb_del_phy";
	EXPECT(adapter.Deinitialization() == ResultStatus::unknownError);
	EXPECT(SimDwc2P4Family::phyHandle != nullptr);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(usbPhyLastDeleted == usbPhyLastCreated);
	EXPECT(SimDwc2P4Family::phyHandle == nullptr);
}


// The destructor of an initialized adapter deinitializes it, as the F4 adapter does.
void TestDestructorDeinitializes() {
	ResetCase();
	{
		SimDwc2P4Adapter adapter;
		EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	}

	EXPECT(CallsAre({ "usb_new_phy", "esp_intr_alloc", "esp_intr_enable", "esp_intr_free", "usb_del_phy" }));
	EXPECT(SimDwc2P4Family::phyHandle == nullptr);
}


// The soft disconnect comes first, so the host sees the detach.
void TestDeinitializationDisconnectsFirst() {
	ResetCase();
	SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
	EXPECT(adapter.IsConnected());
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT((sim.Peek(SimDwc2P4Register::Dctl) & SimDwc2P4Bit::DctlSdis) != 0);
	EXPECT(!adapter.IsConnected());
	EXPECT_EQ(sim.errorCount, 0);
}


// After a successful deinitialization, every operation that returns a status returns noInit until the next SetParameters().
void TestOperationsRefusedAfterDeinitialization() {
	ResetCase();
	SimDwc2P4Adapter adapter;
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::noInit);
	EXPECT(adapter.Disconnect() == ResultStatus::noInit);
	EXPECT(adapter.SetAddress(5) == ResultStatus::noInit);
	EXPECT(adapter.SetParameters(USBDeviceAdapter::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Connect() == ResultStatus::ok);
}


void RunCase(void (*testCase)(), const char* name) {
	const int before = VhalCheck::failCount;
	testCase();
	const SimDwc2P4Controller& sim = SimDwc2P4Controller::Current();
	if (sim.errorCount != 0) {
		std::fprintf(stderr, "%s: the register model counted %u rule errors, the first: %s\n", name, static_cast<unsigned>(sim.errorCount), sim.firstError);
	}

	if (VhalCheck::failCount != before) {
		std::fprintf(stderr, "case failed: %s\n", name);
	}
}


}


int main() {
	RunCase(TestDeinitializationOrder, "TestDeinitializationOrder");
	RunCase(TestDeinitializationFailureKeepsResources, "TestDeinitializationFailureKeepsResources");
	RunCase(TestPhyDeleteFailureKeepsThePhy, "TestPhyDeleteFailureKeepsThePhy");
	RunCase(TestDestructorDeinitializes, "TestDestructorDeinitializes");
	RunCase(TestDeinitializationDisconnectsFirst, "TestDeinitializationDisconnectsFirst");
	RunCase(TestOperationsRefusedAfterDeinitialization, "TestOperationsRefusedAfterDeinitialization");
	return VhalCheck::Finish("TestUsbDeinitializationP4");
}
