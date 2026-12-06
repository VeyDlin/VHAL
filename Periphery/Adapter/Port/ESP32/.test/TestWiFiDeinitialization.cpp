#include <VHAL.h>
#include <esp_wifi.h>
#include <esp_netif.h>
#include <esp_event.h>
#include <nvs_flash.h>
#include <Adapter/Port/ESP32/Common/WiFiAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 Wi-Fi adapter, against the driver, event and netif stand-ins in shim/. The order is
// the one the ESP-IDF examples use (protocol_examples_common/wifi_connect.c, example_wifi_stop): stop the driver if it runs, deinit
// it, then release the netifs. The adapter also unregisters its two event handlers, which the examples do not do, so that no handler
// runs with the adapter after it is gone. The default event loop, lwIP and NVS stay up. A failed deinit keeps the handlers and the
// driver, so a second call finishes the job.


namespace {


int failureCount = 0;
std::vector<std::string> hookLog;
int eventCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestWiFiDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define WIFI_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetStub() {
	wifiStubDriver = {};
	espStubCallLog.clear();
	espStubFailCall.clear();
	espEventHandlers.clear();
	espNetifLiveCount = 0;
	espNetifLastId = 0;
	socketStubRegistry = {};
	hookLog.clear();
	eventCount = 0;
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


int CountCalls(const std::string& call) {
	int count = 0;
	for (const std::string& entry : espStubCallLog) {
		if (entry == call) {
			count++;
		}
	}

	return count;
}


int CountHandlers(esp_event_base_t base) {
	int count = 0;
	for (esp_event_handler_instance_t instance : espEventHandlers) {
		if (std::string(instance->base) == std::string(base)) {
			count++;
		}
	}

	return count;
}


// Exposes the state the adapter keeps for its own checks.
class WiFiProbe : public WiFiAdapterESP {
public:
	WiFiAdapter::State State() const {
		return state;
	}


	IAdapter::PeripheryState Periphery() const {
		return peripheryState;
	}


	bool DriverInitialized() const {
		return driverInitialized;
	}
};


// Brings the adapter up: the netifs (station 1, access point 2), the driver, and the two handlers.
void SetUpInitialized(WiFiProbe& wifi) {
	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::ok);
	wifi.onEvent = [](WiFiAdapter::Event event) {
		(void)event;
		eventCount++;
	};
	WIFI_TRUE(wifiStubDriver.initialized);
	WIFI_TRUE(wifiStubDriver.started);
	WIFI_TRUE(espNetifLiveCount == 2);
	WIFI_TRUE(CountHandlers(WIFI_EVENT) == 1);
	WIFI_TRUE(CountHandlers(IP_EVENT) == 1);
}


// The teardown order: stop, deinit, unregister the two handlers, then destroy the station and access-point netifs.
void TestDeinitializationStopsDeinitsUnregistersAndDestroysNetifs() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	espStubCallLog.clear();

	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);
	WIFI_TRUE(CallsAre({
		"esp_wifi_stop",
		"esp_wifi_deinit",
		"esp_event_handler_instance_unregister:WIFI_EVENT",
		"esp_event_handler_instance_unregister:IP_EVENT",
		"esp_netif_destroy_default_wifi:1",
		"esp_netif_destroy_default_wifi:2",
	}));
	WIFI_TRUE(!wifiStubDriver.initialized);
	WIFI_TRUE(!wifiStubDriver.started);
	WIFI_TRUE(espEventHandlers.empty());
	WIFI_TRUE(espNetifLiveCount == 0);
	WIFI_TRUE(wifi.State() == WiFiAdapter::State::Stopped);
	WIFI_TRUE(!wifi.DriverInitialized());
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::deinitialized);
}


// Stop() already stopped the driver, so Deinitialization() does not stop it a second time.
void TestStoppedDriverIsNotStoppedAgain() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	WIFI_TRUE(wifi.Stop() == ResultStatus::ok);
	espStubCallLog.clear();

	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);
	WIFI_TRUE(CallsAre({
		"esp_wifi_deinit",
		"esp_event_handler_instance_unregister:WIFI_EVENT",
		"esp_event_handler_instance_unregister:IP_EVENT",
		"esp_netif_destroy_default_wifi:1",
		"esp_netif_destroy_default_wifi:2",
	}));
}


// A failing esp_wifi_deinit returns its error with the two handlers, the netifs and the driver kept. A second call finishes.
void TestFailedDeinitKeepsHandlersAndDriver() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	espStubFailCall = "esp_wifi_deinit";

	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::error);
	WIFI_TRUE(wifiStubDriver.initialized);
	WIFI_TRUE(espEventHandlers.size() == 2);
	WIFI_TRUE(espNetifLiveCount == 2);
	WIFI_TRUE(wifi.DriverInitialized());
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::initialized);

	espStubCallLog.clear();
	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);
	WIFI_TRUE(CallsAre({
		"esp_wifi_deinit",
		"esp_event_handler_instance_unregister:WIFI_EVENT",
		"esp_event_handler_instance_unregister:IP_EVENT",
		"esp_netif_destroy_default_wifi:1",
		"esp_netif_destroy_default_wifi:2",
	}));
	WIFI_TRUE(!wifiStubDriver.initialized);
	WIFI_TRUE(espEventHandlers.empty());
	WIFI_TRUE(espNetifLiveCount == 0);
}


// A failing esp_wifi_stop returns its error before anything else is released: the state is still Idle.
void TestFailedStopChangesNothing() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	espStubFailCall = "esp_wifi_stop";

	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::error);
	WIFI_TRUE(wifiStubDriver.initialized);
	WIFI_TRUE(wifiStubDriver.started);
	WIFI_TRUE(espEventHandlers.size() == 2);
	WIFI_TRUE(espNetifLiveCount == 2);
	WIFI_TRUE(wifi.State() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::initialized);
}


// After Deinitialization() every operation that returns a status refuses with noInit and calls no driver function.
void TestOperationsRefuseAfterDeinitialization() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);
	espStubCallLog.clear();

	WiFiAdapter::StationConfig station = {};
	WiFiAdapter::AccessPointConfig accessPoint = {};
	WIFI_TRUE(wifi.ConnectAsync(station) == ResultStatus::noInit);
	WIFI_TRUE(wifi.Disconnect() == ResultStatus::noInit);
	WIFI_TRUE(wifi.Scan(nullptr).IsErr());
	WIFI_TRUE(wifi.Scan(nullptr).Error() == ResultStatus::noInit);
	WIFI_TRUE(wifi.StartAccessPoint(accessPoint) == ResultStatus::noInit);
	WIFI_TRUE(wifi.StopAccessPoint() == ResultStatus::noInit);
	WIFI_TRUE(wifi.Stop() == ResultStatus::noInit);
	WIFI_TRUE(wifi.GetRssi().IsErr());
	WIFI_TRUE(wifi.GetRssi().Error() == ResultStatus::noInit);
	WIFI_TRUE(wifi.GetMacAddress().IsErr());
	WIFI_TRUE(wifi.GetMacAddress().Error() == ResultStatus::noInit);
	WIFI_TRUE(wifi.GetIpInfo().IsErr());
	WIFI_TRUE(wifi.GetIpInfo().Error() == ResultStatus::noInit);
	WIFI_TRUE(wifi.SetPowerSave(WiFiAdapter::PowerSave::None) == ResultStatus::noInit);
	WIFI_TRUE(wifi.SetTxPower(10) == ResultStatus::noInit);
	WIFI_TRUE(espStubCallLog.empty());
}


// SetParameters() brings the adapter back: the driver runs again, the handlers and netifs are registered again, and an event
// reaches the adapter.
void TestSetParametersWorksAgain() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);

	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::ok);
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::initialized);
	WIFI_TRUE(wifi.State() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifiStubDriver.started);
	WIFI_TRUE(espEventHandlers.size() == 2);
	WIFI_TRUE(espNetifLiveCount == 2);
	WIFI_TRUE(wifi.GetMacAddress().IsErr() == false);

	eventCount = 0;
	EspEventFire(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, nullptr);
	WIFI_TRUE(eventCount == 1);
	WIFI_TRUE(wifi.State() == WiFiAdapter::State::Linked);
}


// Once the handlers are unregistered, an event does not reach the adapter.
void TestHandlersDoNotRunAfterDeinitialization() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);

	EspEventFire(WIFI_EVENT, WIFI_EVENT_AP_START, nullptr);
	WIFI_TRUE(eventCount == 1);

	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);
	EspEventFire(WIFI_EVENT, WIFI_EVENT_AP_START, nullptr);
	WIFI_TRUE(eventCount == 1);
}


// The before-hook sees the driver running and the handlers registered. The after-hook sees both released.
void TestHooksRunInOrder() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);

	wifi.beforePeripheryDeinitialization = [&wifi]() -> ResultStatus {
		hookLog.push_back((wifiStubDriver.initialized && espEventHandlers.size() == 2) ? "before:live" : "before:released");
		WIFI_TRUE(wifi.State() == WiFiAdapter::State::Idle);
		return ResultStatus::ok;
	};
	wifi.afterPeripheryDeinitialization = [&wifi]() -> ResultStatus {
		hookLog.push_back((!wifiStubDriver.initialized && espEventHandlers.empty()) ? "after:released" : "after:live");
		WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);
	WIFI_TRUE(hookLog.size() == 2);
	WIFI_TRUE(hookLog.size() == 2 && hookLog[0] == "before:live");
	WIFI_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the driver, the handlers and the netifs unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	wifi.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	espStubCallLog.clear();

	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::error);
	WIFI_TRUE(espStubCallLog.empty());
	WIFI_TRUE(wifiStubDriver.initialized);
	WIFI_TRUE(espEventHandlers.size() == 2);
	WIFI_TRUE(espNetifLiveCount == 2);
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::initialized);

	// Once the hook passes, a second call releases everything, so the adapter leaves nothing behind.
	wifi.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::ok;
	};
	WIFI_TRUE(wifi.Deinitialization() == ResultStatus::ok);
	WIFI_TRUE(espEventHandlers.empty());
	WIFI_TRUE(espNetifLiveCount == 0);
}


// The failed start rolls its handler back, so the retry registers the station handler again and it is the only one: no event
// runs twice.
void TestRetryAfterRollbackRegistersEachHandlerOnce() {
	ResetStub();
	WiFiProbe wifi;
	espStubFailCall = "esp_event_handler_instance_register:IP_EVENT";

	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::error);
	WIFI_TRUE(CountHandlers(WIFI_EVENT) == 0);
	WIFI_TRUE(CountHandlers(IP_EVENT) == 0);

	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::ok);
	WIFI_TRUE(CountCalls("esp_event_handler_instance_register:WIFI_EVENT") == 2);
	WIFI_TRUE(CountHandlers(WIFI_EVENT) == 1);
	WIFI_TRUE(CountHandlers(IP_EVENT) == 1);

	eventCount = 0;
	wifi.onEvent = [](WiFiAdapter::Event event) {
		(void)event;
		eventCount++;
	};
	EspEventFire(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, nullptr);
	WIFI_TRUE(eventCount == 1);
}


// Hooks of a start that fails: the start's own after-hook and both deinitialization hooks must not run.
void SetUpRollbackHooks(WiFiProbe& wifi) {
	wifi.afterPeripheryInitialization = []() -> ResultStatus {
		hookLog.push_back("init:after");
		return ResultStatus::ok;
	};
	wifi.beforePeripheryDeinitialization = []() -> ResultStatus {
		hookLog.push_back("deinit:before");
		return ResultStatus::ok;
	};
	wifi.afterPeripheryDeinitialization = []() -> ResultStatus {
		hookLog.push_back("deinit:after");
		return ResultStatus::ok;
	};
}


// A failed registration of the access-point handler rolls the start back: the driver is deinitialized, both netifs are destroyed,
// the station handler is unregistered, and no hook of the start or of the deinitialization runs. A retry then starts clean.
void TestFailedRegistrationRollsBack() {
	ResetStub();
	WiFiProbe wifi;
	SetUpRollbackHooks(wifi);
	espStubFailCall = "esp_event_handler_instance_register:IP_EVENT";

	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::error);
	WIFI_TRUE(CallsAre({
		"esp_event_handler_instance_register:WIFI_EVENT",
		"esp_event_handler_instance_register:IP_EVENT",
		"esp_wifi_deinit",
		"esp_event_handler_instance_unregister:WIFI_EVENT",
		"esp_netif_destroy_default_wifi:1",
		"esp_netif_destroy_default_wifi:2",
	}));
	WIFI_TRUE(espEventHandlers.empty());
	WIFI_TRUE(espNetifLiveCount == 0);
	WIFI_TRUE(!wifiStubDriver.initialized);
	WIFI_TRUE(!wifiStubDriver.started);
	WIFI_TRUE(!wifi.DriverInitialized());
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::notInitialized);
	WIFI_TRUE(hookLog.empty());

	espStubCallLog.clear();
	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::ok);
	WIFI_TRUE(wifiStubDriver.started);
	WIFI_TRUE(espEventHandlers.size() == 2);
	WIFI_TRUE(espNetifLiveCount == 2);
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::initialized);
}


// A failed esp_wifi_start rolls the start back the same way: the driver, both handlers and both netifs are released.
void TestFailedStartRollsBack() {
	ResetStub();
	WiFiProbe wifi;
	SetUpRollbackHooks(wifi);
	espStubFailCall = "esp_wifi_start";

	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::error);
	WIFI_TRUE(CallsAre({
		"esp_event_handler_instance_register:WIFI_EVENT",
		"esp_event_handler_instance_register:IP_EVENT",
		"esp_wifi_start",
		"esp_wifi_deinit",
		"esp_event_handler_instance_unregister:WIFI_EVENT",
		"esp_event_handler_instance_unregister:IP_EVENT",
		"esp_netif_destroy_default_wifi:1",
		"esp_netif_destroy_default_wifi:2",
	}));
	WIFI_TRUE(espEventHandlers.empty());
	WIFI_TRUE(espNetifLiveCount == 0);
	WIFI_TRUE(!wifiStubDriver.initialized);
	WIFI_TRUE(hookLog.empty());

	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::ok);
	WIFI_TRUE(wifiStubDriver.started);
	WIFI_TRUE(espEventHandlers.size() == 2);
	WIFI_TRUE(espNetifLiveCount == 2);
}


// A failing step of a second SetParameters() on a running driver keeps the driver: this call did not create it.
void TestFailedRestartKeepsARunningDriver() {
	ResetStub();
	WiFiProbe wifi;
	SetUpInitialized(wifi);
	espStubFailCall = "esp_wifi_set_ps";

	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::error);
	WIFI_TRUE(wifiStubDriver.initialized);
	WIFI_TRUE(wifiStubDriver.started);
	WIFI_TRUE(espEventHandlers.size() == 2);
	WIFI_TRUE(espNetifLiveCount == 2);
	WIFI_TRUE(wifi.Periphery() == IAdapter::PeripheryState::initialized);
}


// The destructor tears down an initialized adapter. A never-initialized adapter and a deinitialized one make no call.
void TestDestructorTearsDownAnInitializedAdapter() {
	ResetStub();
	{
		WiFiProbe neverInitialized;
	}
	WIFI_TRUE(espStubCallLog.empty());

	ResetStub();
	{
		WiFiProbe initialized;
		SetUpInitialized(initialized);
		espStubCallLog.clear();
	}
	WIFI_TRUE(CallsAre({
		"esp_wifi_stop",
		"esp_wifi_deinit",
		"esp_event_handler_instance_unregister:WIFI_EVENT",
		"esp_event_handler_instance_unregister:IP_EVENT",
		"esp_netif_destroy_default_wifi:1",
		"esp_netif_destroy_default_wifi:2",
	}));
	WIFI_TRUE(espEventHandlers.empty());
	WIFI_TRUE(espNetifLiveCount == 0);

	ResetStub();
	{
		WiFiProbe deinitialized;
		SetUpInitialized(deinitialized);
		WIFI_TRUE(deinitialized.Deinitialization() == ResultStatus::ok);
		espStubCallLog.clear();
	}
	WIFI_TRUE(espStubCallLog.empty());
}


}


int main() {
	TestDeinitializationStopsDeinitsUnregistersAndDestroysNetifs();
	TestStoppedDriverIsNotStoppedAgain();
	TestFailedDeinitKeepsHandlersAndDriver();
	TestFailedStopChangesNothing();
	TestOperationsRefuseAfterDeinitialization();
	TestSetParametersWorksAgain();
	TestHandlersDoNotRunAfterDeinitialization();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestRetryAfterRollbackRegistersEachHandlerOnce();
	TestFailedRegistrationRollsBack();
	TestFailedStartRollsBack();
	TestFailedRestartKeepsARunningDriver();
	TestDestructorTearsDownAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestWiFiDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestWiFiDeinitialization: all checks passed\n");
	return 0;
}
