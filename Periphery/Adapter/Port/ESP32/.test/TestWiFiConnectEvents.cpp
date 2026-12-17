#include <VHAL.h>
#include <esp_wifi.h>
#include <esp_netif.h>
#include <esp_event.h>
#include <nvs_flash.h>
#include <Adapter/Port/ESP32/Common/WiFiAdapterESP.h>
#include <cstdio>
#include <vector>

// Host tests for the connection events of the ESP32 Wi-Fi adapter, against the driver and event stand-ins in shim/. A disconnect with
// WIFI_REASON_ASSOC_LEAVE during Connecting is skipped only when ConnectAsync() dropped a link or join first, because then the driver
// reports that old link late. From Idle nothing was dropped, so the same reason fails the attempt. The driver stand-in raises no event
// for esp_wifi_disconnect(), so the tests fire the old link's late event themselves.


namespace {


int failureCount = 0;
std::vector<WiFiAdapter::Event> eventLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestWiFiConnectEvents.cpp:%d: check failed: %s\n", line, expression);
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
	espNetifApCreateCount = 0;
	socketStubRegistry = {};
	eventLog.clear();
}


// Brings the station up from Idle and records the events the adapter raises.
void SetUpStarted(WiFiAdapterESP& wifi) {
	WIFI_TRUE(wifi.SetParameters(WiFiAdapterESP::Parameters()) == ResultStatus::ok);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	wifi.onEvent = [](WiFiAdapter::Event event) {
		eventLog.push_back(event);
	};
}


WiFiAdapter::StationConfig MakeStation() {
	WiFiAdapter::StationConfig station = {};
	station.ssid = "vhal-test";
	station.password = "vhal-password";
	return station;
}


// Raises WIFI_EVENT_STA_DISCONNECTED with the given driver reason, as the default event loop delivers it to the adapter.
void FireDisconnect(uint8 reason) {
	wifi_event_sta_disconnected_t info = {};
	info.reason = reason;
	EspEventFire(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &info);
}


// Makes the link of a joined station: the driver reports the association, so the adapter is Linked.
void JoinLink(WiFiAdapterESP& wifi) {
	WIFI_TRUE(wifi.ConnectAsync(MakeStation()) == ResultStatus::ok);
	EspEventFire(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, nullptr);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Linked);
	eventLog.clear();
}


// The first attempt from Idle: nothing was joined, so no old link's leave is expected. A leave with reason 8 is the attempt's own
// failure and must fail it at once, with the reason the mapping gives for reason 8 (Requested).
void TestWifiFirstConnectReason8Fails() {
	ResetStub();
	WiFiAdapterESP wifi;
	SetUpStarted(wifi);

	WIFI_TRUE(wifi.ConnectAsync(MakeStation()) == ResultStatus::ok);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Connecting);

	FireDisconnect(WIFI_REASON_ASSOC_LEAVE);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifi.GetLastDisconnectReason() == WiFiAdapter::DisconnectReason::Requested);
	WIFI_TRUE(eventLog.size() == 1 && eventLog[0] == WiFiAdapter::Event::Disconnected);
}


// A reconnect from a joined link: ConnectAsync() drops the link, so its late reason-8 event is ignored and the attempt stays Connecting.
// The next reason-8 event is the attempt's own and fails it.
void TestWifiReconnectIgnoresOldLinkLeave() {
	ResetStub();
	WiFiAdapterESP wifi;
	SetUpStarted(wifi);
	JoinLink(wifi);

	WIFI_TRUE(wifi.ConnectAsync(MakeStation()) == ResultStatus::ok);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Connecting);

	FireDisconnect(WIFI_REASON_ASSOC_LEAVE);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Connecting);
	WIFI_TRUE(eventLog.empty());

	FireDisconnect(WIFI_REASON_ASSOC_LEAVE);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifi.GetLastDisconnectReason() == WiFiAdapter::DisconnectReason::Requested);
	WIFI_TRUE(eventLog.size() == 1 && eventLog[0] == WiFiAdapter::Event::Disconnected);
}


// A reconnect from a joined link where the driver reports another reason: the attempt fails at once, the old link's leave is not waited for.
void TestWifiReconnectOtherReasonFails() {
	ResetStub();
	WiFiAdapterESP wifi;
	SetUpStarted(wifi);
	JoinLink(wifi);

	WIFI_TRUE(wifi.ConnectAsync(MakeStation()) == ResultStatus::ok);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Connecting);

	FireDisconnect(WIFI_REASON_AUTH_FAIL);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifi.GetLastDisconnectReason() == WiFiAdapter::DisconnectReason::AuthenticationFailed);
	WIFI_TRUE(eventLog.size() == 1 && eventLog[0] == WiFiAdapter::Event::Disconnected);
}


// Disconnect() settles the state and the reason itself. The driver's leave for that link arrives afterwards and changes nothing.
void TestWifiLateLeaveAfterDisconnectChangesNothing() {
	ResetStub();
	WiFiAdapterESP wifi;
	SetUpStarted(wifi);
	JoinLink(wifi);

	WIFI_TRUE(wifi.Disconnect() == ResultStatus::ok);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifi.GetLastDisconnectReason() == WiFiAdapter::DisconnectReason::Requested);
	WIFI_TRUE(eventLog.empty());

	FireDisconnect(WIFI_REASON_ASSOC_LEAVE);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifi.GetLastDisconnectReason() == WiFiAdapter::DisconnectReason::Requested);
	WIFI_TRUE(eventLog.empty());
}


// A Disconnect() that comes before the old link's leave clears the expectation of that leave. The late leave is ignored in Idle, and
// the next attempt from Idle takes its own reason-8 event as a failure.
void TestWifiDisconnectClearsOldLinkExpectation() {
	ResetStub();
	WiFiAdapterESP wifi;
	SetUpStarted(wifi);
	JoinLink(wifi);

	WIFI_TRUE(wifi.ConnectAsync(MakeStation()) == ResultStatus::ok);
	WIFI_TRUE(wifi.Disconnect() == ResultStatus::ok);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	FireDisconnect(WIFI_REASON_ASSOC_LEAVE);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	eventLog.clear();

	WIFI_TRUE(wifi.ConnectAsync(MakeStation()) == ResultStatus::ok);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Connecting);

	FireDisconnect(WIFI_REASON_ASSOC_LEAVE);
	WIFI_TRUE(wifi.GetState() == WiFiAdapter::State::Idle);
	WIFI_TRUE(wifi.GetLastDisconnectReason() == WiFiAdapter::DisconnectReason::Requested);
	WIFI_TRUE(eventLog.size() == 1);
}


}


int main() {
	TestWifiFirstConnectReason8Fails();
	TestWifiReconnectIgnoresOldLinkLeave();
	TestWifiReconnectOtherReasonFails();
	TestWifiLateLeaveAfterDisconnectChangesNothing();
	TestWifiDisconnectClearsOldLinkExpectation();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestWiFiConnectEvents: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestWiFiConnectEvents: all checks passed\n");
	return 0;
}
