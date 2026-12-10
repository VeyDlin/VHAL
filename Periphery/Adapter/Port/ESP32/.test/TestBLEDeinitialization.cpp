#include <VHAL.h>
#include <esp_bt.h>
#include <esp_random.h>
#include <nvs_flash.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <host/ble_att.h>
#include <host/ble_gap.h>
#include <host/ble_gatt.h>
#include <host/ble_hs.h>
#include <host/ble_hs_adv.h>
#include <host/ble_hs_id.h>
#include <host/ble_hs_mbuf.h>
#include <host/ble_sm.h>
#include <host/ble_store.h>
#include <os/os_mbuf.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include <Adapter/Port/ESP32/Common/BLEAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 BLE adapter, against the NimBLE and controller stand-ins in shim/. The
// teardown is nimble_port_stop(), then a bounded wait for the host task to leave nimble_port_run(), then nimble_port_deinit().
// The host task is run by the test: the wait hook below runs it on the first wait after the stop, so the wait really waits.
// A failed start releases the same stack, so SetParameters() can be called again.


namespace {


// The wait for the host task is bounded by this many milliseconds in the adapter.
constexpr uint32 hostExitBoundMs = 1000;

int failureCount = 0;
bool hostExitsOnWait = true;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestBLEDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define BLE_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetStub() {
	espStubCallLog.clear();
	espStubFailCall.clear();
	bleStubControllerUp = false;
	bleStubStopCalled = false;
	bleStubHostTask = nullptr;
	bleStubSyncOnStart = true;
	hostExitsOnWait = true;
	System::tickLow = 0;
	System::rtosDelayMsHandle = nullptr;
}


// Each wait after nimble_port_stop() advances the clock by the delay, so the bound is reached without real time passing. The
// first wait runs the host task, which leaves nimble_port_run() because the stop was called. A wait before the stop is the
// sync wait of a start, which only advances the clock.
void InstallExitOnWait() {
	System::rtosDelayMsHandle = [](uint32 delay) -> bool {
		if (!bleStubStopCalled) {
			System::tickLow = System::tickLow + delay;
			return true;
		}

		EspStubLog("wait");
		System::tickLow = System::tickLow + delay;
		if (hostExitsOnWait && bleStubHostTask != nullptr) {
			TaskFunction_t task = bleStubHostTask;
			task(nullptr);
		}

		return true;
	};
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (espStubCallLog.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != espStubCallLog[i]) {
			return false;
		}
	}

	return true;
}


// True when the log ends with the expected calls, so the start's own calls before them do not matter.
bool LogEndsWith(const std::vector<std::string>& expected) {
	if (espStubCallLog.size() < expected.size()) {
		return false;
	}

	std::size_t offset = espStubCallLog.size() - expected.size();
	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != espStubCallLog[offset + i]) {
			return false;
		}
	}

	return true;
}


int CountCalls(const std::string& call) {
	int count = 0;
	for (const std::string& entry : espStubCallLog) {
		if (entry == call) {
			count++;
		}
	}

	return count;
}


// Exposes the state the adapter keeps for its own checks.
class BLEProbe : public BLEAdapterESP {
public:
	IAdapter::PeripheryState Periphery() const {
		return peripheryState;
	}
};


// The calls of one full teardown with the host task leaving on the first wait.
const std::vector<std::string> teardownCalls = {
	"nimble_port_stop",
	"wait",
	"nimble_port_run",
	"nimble_port_freertos_deinit",
	"nimble_port_deinit",
};


// Brings the adapter up on the stand-ins, and clears the log of the start.
void SetUpStarted(BLEProbe& ble) {
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::initialized);
	espStubCallLog.clear();
}


// The order: stop the host, wait for its task to leave, then deinitialize the host and the controller.
void TestDeinitializationStopsWaitsAndDeinits() {
	ResetStub();
	InstallExitOnWait();
	BLEProbe ble;
	SetUpStarted(ble);

	bool stateSeenByHook = false;
	ble.afterPeripheryDeinitialization = [&ble, &stateSeenByHook]() {
		stateSeenByHook = (ble.Periphery() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(CallsAre(teardownCalls));
	BLE_TRUE(!ble.IsStarted());
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::deinitialized);
	BLE_TRUE(stateSeenByHook);
}


// A host task that never leaves nimble_port_run() makes the wait return timeout. Nothing is deinitialized, and the adapter
// keeps its state.
void TestHostThatNeverExitsTimesOut() {
	ResetStub();
	InstallExitOnWait();
	hostExitsOnWait = false;
	BLEProbe ble;
	SetUpStarted(ble);

	uint64 startTick = System::GetMs();
	BLE_TRUE(ble.Deinitialization() == ResultStatus::timeout);
	BLE_TRUE(System::GetMs() - startTick >= static_cast<uint64>(hostExitBoundMs));
	BLE_TRUE(CountCalls("nimble_port_stop") == 1);
	BLE_TRUE(CountCalls("nimble_port_deinit") == 0);
	BLE_TRUE(CountCalls("nimble_port_freertos_deinit") == 0);
	BLE_TRUE(bleStubControllerUp);
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::initialized);

	// The host task can leave now, so the teardown that was cut short is finished and everything is released.
	hostExitsOnWait = true;
	espStubCallLog.clear();
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(CallsAre(teardownCalls));
	BLE_TRUE(!ble.IsStarted());
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(bleStubHostTask == nullptr);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::deinitialized);
}


// After Deinitialization() every operation that returns a status refuses with noInit and calls no stack function, except
// Stop(), which keeps its notSupported.
void TestOperationsRefuseAfterDeinitialization() {
	ResetStub();
	InstallExitOnWait();
	BLEProbe ble;
	SetUpStarted(ble);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	espStubCallLog.clear();

	BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
	BLEAdapter::CharacteristicStatic<1> level(BLEAdapter::Uuid(0x2A6F), { .read = true, .notify = true });
	BLEAdapter::AdvertisingConfig advertising = {};
	BLEAdapter::ScanConfig scan = {};

	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.StartAdvertising(advertising) == ResultStatus::noInit);
	BLE_TRUE(ble.StopAdvertising() == ResultStatus::noInit);
	BLE_TRUE(ble.Notify(level) == ResultStatus::noInit);
	BLE_TRUE(ble.Disconnect(1) == ResultStatus::noInit);
	BLE_TRUE(ble.GetRssi(1).IsErr());
	BLE_TRUE(ble.GetRssi(1).Error() == ResultStatus::noInit);
	BLE_TRUE(ble.GetMtu(1).IsErr());
	BLE_TRUE(ble.GetMtu(1).Error() == ResultStatus::noInit);
	BLE_TRUE(ble.GetAddress().IsErr());
	BLE_TRUE(ble.GetAddress().Error() == ResultStatus::noInit);
	BLE_TRUE(ble.GetPeerAddress(1).IsErr());
	BLE_TRUE(ble.GetPeerAddress(1).Error() == ResultStatus::noInit);
	BLE_TRUE(ble.StartScan(scan, [](const BLEAdapter::ScanResult& result) {
		(void)result;
	}) == ResultStatus::noInit);
	BLE_TRUE(ble.StopScan() == ResultStatus::noInit);
	BLE_TRUE(ble.SetTxPower(0) == ResultStatus::noInit);
	BLE_TRUE(ble.Stop() == ResultStatus::notSupported);
	BLE_TRUE(espStubCallLog.empty());
}


// SetParameters() brings the adapter back: the controller and the host start again, and the adapter is initialized.
void TestSetParametersWorksAgain() {
	ResetStub();
	InstallExitOnWait();
	BLEProbe ble;
	SetUpStarted(ble);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);

	espStubCallLog.clear();
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::initialized);
	BLE_TRUE(bleStubControllerUp);
	BLE_TRUE(CountCalls("nimble_port_init") == 1);
	BLE_TRUE(CountCalls("nimble_port_freertos_init") == 1);

	BLE_TRUE(!ble.GetRssi(1).IsErr());
	espStubCallLog.clear();
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(CallsAre(teardownCalls));
}


// A before-hook that fails returns its status, and nothing is released or changed.
void TestFailingBeforeHookChangesNothing() {
	ResetStub();
	InstallExitOnWait();
	BLEProbe ble;
	SetUpStarted(ble);

	ble.beforePeripheryDeinitialization = []() {
		return ResultStatus::busy;
	};

	BLE_TRUE(ble.Deinitialization() == ResultStatus::busy);
	BLE_TRUE(espStubCallLog.empty());
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(bleStubControllerUp);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::initialized);
	// The failing hook is replaced by one that passes, and the teardown then releases everything the adapter held.
	ble.beforePeripheryDeinitialization = []() {
		return ResultStatus::ok;
	};

	espStubCallLog.clear();
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(CallsAre(teardownCalls));
	BLE_TRUE(!ble.IsStarted());
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(bleStubHostTask == nullptr);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::deinitialized);

	ResetStub();
	BLEProbe unstarted;
	unstarted.beforePeripheryInitialization = []() {
		return ResultStatus::busy;
	};

	BLE_TRUE(unstarted.SetParameters(BLEAdapter::Parameters()) == ResultStatus::busy);
	BLE_TRUE(espStubCallLog.empty());
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(unstarted.Periphery() == IAdapter::PeripheryState::notInitialized);
}


// A stop that fails returns its error, and the host, the controller and the state are kept. A second call finishes.
void TestFailedStopChangesNothing() {
	ResetStub();
	InstallExitOnWait();
	BLEProbe ble;
	SetUpStarted(ble);
	espStubFailCall = "nimble_port_stop";

	BLE_TRUE(ble.Deinitialization() == ResultStatus::error);
	BLE_TRUE(CallsAre({ "nimble_port_stop" }));
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(bleStubControllerUp);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::initialized);

	espStubCallLog.clear();
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(CallsAre(teardownCalls));
}


// A start whose sync wait times out releases the host and the controller, returns timeout, and a retry starts clean.
void TestFailedSyncTimeoutRollsBack() {
	ResetStub();
	InstallExitOnWait();
	bleStubSyncOnStart = false;
	BLEProbe ble;

	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::timeout);
	BLE_TRUE(LogEndsWith(teardownCalls));
	BLE_TRUE(!ble.IsStarted());
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::notInitialized);

	bleStubSyncOnStart = true;
	espStubCallLog.clear();
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::initialized);
	BLE_TRUE(bleStubControllerUp);
	BLE_TRUE(CountCalls("nimble_port_init") == 1);

	espStubCallLog.clear();
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(CallsAre(teardownCalls));
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(bleStubHostTask == nullptr);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::deinitialized);
}


// A GATT registration that fails before the host task exists releases the controller only, returns its error, and a retry
// starts clean.
void TestFailedGattRegistrationRollsBack() {
	ResetStub();
	InstallExitOnWait();
	BLEProbe ble;
	espStubFailCall = "ble_gatts_add_svcs";

	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::outOfMemory);
	BLE_TRUE(CallsAre({
		"nimble_port_init",
		"ble_store_config_init",
		"ble_svc_gap_init",
		"ble_svc_gatt_init",
		"ble_gatts_count_cfg",
		"ble_gatts_add_svcs",
		"nimble_port_deinit",
	}));
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(!ble.IsStarted());
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::notInitialized);

	espStubCallLog.clear();
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(bleStubControllerUp);

	espStubCallLog.clear();
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(CallsAre(teardownCalls));
	BLE_TRUE(!bleStubControllerUp);
	BLE_TRUE(bleStubHostTask == nullptr);
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::deinitialized);
}


// An adapter that is destroyed while started tears the stack down, as Deinitialization() does.
void TestDestructorTearsDownStartedAdapter() {
	ResetStub();
	InstallExitOnWait();
	{
		BLEProbe ble;
		SetUpStarted(ble);
	}

	BLE_TRUE(CallsAre(teardownCalls));
	BLE_TRUE(!bleStubControllerUp);
}


// An adapter that never started has nothing to release. Deinitialization() reports ok and does not call the stack, and a
// second call does the same.
void TestNeverStartedDeinitializationChangesNothingInTheStack() {
	ResetStub();
	BLEProbe ble;

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(espStubCallLog.empty());
	BLE_TRUE(ble.Periphery() == IAdapter::PeripheryState::deinitialized);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
	BLE_TRUE(espStubCallLog.empty());
}


}


int main() {
	TestDeinitializationStopsWaitsAndDeinits();
	TestHostThatNeverExitsTimesOut();
	TestOperationsRefuseAfterDeinitialization();
	TestSetParametersWorksAgain();
	TestFailingBeforeHookChangesNothing();
	TestFailedStopChangesNothing();
	TestFailedSyncTimeoutRollsBack();
	TestFailedGattRegistrationRollsBack();
	TestDestructorTearsDownStartedAdapter();
	TestNeverStartedDeinitializationChangesNothingInTheStack();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLEDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBLEDeinitialization: all checks passed\n");
	return 0;
}
