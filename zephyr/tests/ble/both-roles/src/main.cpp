#include <Bsp.h>
#include <VHAL.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <string.h>
#include <new>

extern "C" {
#include "babblekit/testcase.h"
}


// One VHAL device with both roles, and two plain peers in two other devices. In the first part the device advertises for 3000 ms and
// connects as a central to the plain peripheral. Its advertising has to end after 3000 ms with one AdvertisingStopped, while the central
// link stays up. In the second part a plain central connects to the device, and the advertising has to end without an AdvertisingStopped.
// The device returns from its test main with its result.
namespace {


// The name of the plain peripheral (bench/peer), and the name and the order of the parts of the run.
const char *peripheralName = "BleClientPeer";
const char *ownName = "BothRoles";
constexpr uint32 advertisingFirstMs = 3000U;
constexpr int64 advertisingLowMs = 2500;
constexpr int64 advertisingHighMs = 3500;
constexpr uint32 waitForPeerMs = 12000U;
constexpr uint32 waitForConnectionMs = 20000U;
constexpr uint32 quietAfterConnectMs = 2000U;


// What the events of the run have counted.
struct Tally {
	uint32 connections = 0U;
	uint32 disconnections = 0U;
	uint32 advertisingStops = 0U;
	uint32 otherEvents = 0U;
	int64 advertisingStarted = 0;
	int64 advertisingStopped = 0;
	bool connectAttempt = false;
	bool centralUp = false;
	bool peripheralUp = false;
	ABle::ConnectionHandle centralLink = ABle::invalidConnection;
	ABle::ConnectionHandle peripheralLink = ABle::invalidConnection;
	bool peerFound = false;
	ABle::Address peer;
};

Tally tally;


const char *EventName(ABle::Event event) {
	switch (event) {
		case ABle::Event::Connected:
			return "Connected";

		case ABle::Event::Disconnected:
			return "Disconnected";

		case ABle::Event::AdvertisingStopped:
			return "AdvertisingStopped";

		case ABle::Event::MtuChanged:
			return "MtuChanged";

		case ABle::Event::ConnectFailed:
			return "ConnectFailed";

		case ABle::Event::ConnectCancelled:
			return "ConnectCancelled";

		default:
			return "Unknown";
	}
}


void ExpectCount(const char *name, uint32 actual, uint32 expected) {
	if (actual != expected) {
		TEST_FAIL("both roles: %s is %u, expected %u", name, static_cast<unsigned int>(actual), static_cast<unsigned int>(expected));
	}
}


// Runs in the host task. The role of a connection is the one of the call that started it: a Connect() call gives the central link, and a
// connection that no call asked for is the peripheral's.
void OnEvent(ABle::Event event, ABle::ConnectionHandle connection) {
	printk("EVENT %s %u\n", EventName(event), static_cast<unsigned int>(connection));
	switch (event) {
		case ABle::Event::Connected: {
			tally.connections++;
			if (tally.connectAttempt) {
				tally.connectAttempt = false;
				tally.centralUp = true;
				tally.centralLink = connection;
			} else {
				tally.peripheralUp = true;
				tally.peripheralLink = connection;
			}

			break;
		}

		case ABle::Event::Disconnected: {
			tally.disconnections++;
			if (connection == tally.centralLink && tally.centralUp) {
				tally.centralUp = false;
			} else if (connection == tally.peripheralLink && tally.peripheralUp) {
				tally.peripheralUp = false;
			} else {
				TEST_FAIL("both roles: Disconnected of connection %u, which is no link", static_cast<unsigned int>(connection));
			}

			break;
		}

		case ABle::Event::AdvertisingStopped: {
			tally.advertisingStops++;
			tally.advertisingStopped = k_uptime_get();
			break;
		}

		case ABle::Event::MtuChanged: {
			break;
		}

		default: {
			tally.otherEvents++;
			TEST_FAIL("both roles: unexpected event %s", EventName(event));
		}
	}
}


bool SameAddress(const ABle::Address& first, const ABle::Address& second) {
	for (uint8 index = 0U; index < MacAddress::size; index++) {
		if (first.address.bytes[index] != second.address.bytes[index]) {
			return false;
		}
	}

	return first.type == second.type;
}


// Runs in the host task. The plain peripheral is taken from its complete name, and only once.
void OnScan(const ABle::ScanResult& result) {
	if (tally.peerFound) {
		return;
	}

	const uint8 *field = nullptr;
	uint8 fieldSize = 0U;
	bool named = ABle::FindAdvertisingField(result.data, result.dataSize, ABle::fieldCompleteName, field, fieldSize)
		|| ABle::FindAdvertisingField(result.data, result.dataSize, ABle::fieldShortName, field, fieldSize);
	if (named && fieldSize == strlen(peripheralName) && memcmp(field, peripheralName, fieldSize) == 0) {
		tally.peerFound = true;
		tally.peer = result.address;
	}
}


template<typename Condition>
bool WaitFor(Condition condition, uint32 limitMs) {
	int64 deadline = k_uptime_get() + limitMs;
	while (!condition()) {
		if (k_uptime_get() > deadline) {
			return false;
		}

		k_sleep(K_MSEC(5));
	}

	return true;
}


void RunFirstPart(ABle& ble) {
	tally.advertisingStarted = k_uptime_get();
	ResultStatus status = ble.StartAdvertising({ .durationMs = advertisingFirstMs });
	ExpectCount("StartAdvertising, first part", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	status = ble.StartScan({ .active = true, .durationMs = 15000U, .filterDuplicates = false }, OnScan);
	ExpectCount("StartScan", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	if (!WaitFor([]() { return tally.peerFound; }, waitForPeerMs)) {
		TEST_FAIL("both roles: the plain peripheral was not found");
	}

	status = ble.StopScan();
	ExpectCount("StopScan", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	tally.connectAttempt = true;
	ABle::ConnectConfig config;
	status = ble.Connect(tally.peer, config);
	ExpectCount("Connect", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	if (!WaitFor([]() { return tally.centralUp; }, waitForPeerMs)) {
		TEST_FAIL("both roles: the central link did not come up");
	}

	if (!WaitFor([]() { return tally.advertisingStops > 0U; }, advertisingFirstMs + waitForPeerMs)) {
		TEST_FAIL("both roles: the advertising did not stop");
	}

	int64 advertisedMs = tally.advertisingStopped - tally.advertisingStarted;
	ExpectCount("AdvertisingStopped of the first part", tally.advertisingStops, 1U);
	if (advertisedMs < advertisingLowMs || advertisedMs > advertisingHighMs) {
		TEST_FAIL("both roles: the advertising stopped after %d ms, expected about %u ms", static_cast<int>(advertisedMs),
			static_cast<unsigned int>(advertisingFirstMs));
	}

	if (!tally.centralUp) {
		TEST_FAIL("both roles: the central link ended with the advertising");
	}

	status = ble.Disconnect(tally.centralLink);
	ExpectCount("Disconnect of the central link", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));
	if (!WaitFor([]() { return !tally.centralUp; }, waitForPeerMs)) {
		TEST_FAIL("both roles: the central link did not end");
	}
}


void RunSecondPart(ABle& ble) {
	tally.advertisingStarted = k_uptime_get();
	ResultStatus status = ble.StartAdvertising({ .durationMs = 0U });
	ExpectCount("StartAdvertising, second part", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	if (!WaitFor([]() { return tally.peripheralUp; }, waitForConnectionMs)) {
		TEST_FAIL("both roles: no central connected to the peripheral");
	}

	// The connection ends the advertising. No AdvertisingStopped comes for it, so the count stays at the one of the first part.
	k_sleep(K_MSEC(quietAfterConnectMs));
	ExpectCount("AdvertisingStopped after a peer connected", tally.advertisingStops, 1U);
	ExpectCount("peripheral links up", tally.peripheralUp ? 1U : 0U, 1U);

	status = ble.Disconnect(tally.peripheralLink);
	ExpectCount("Disconnect of the peripheral link", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));
	if (!WaitFor([]() { return !tally.peripheralUp; }, waitForPeerMs)) {
		TEST_FAIL("both roles: the peripheral link did not end");
	}
}


// The adapter lives until the device ends, in storage that is never destroyed: a destructor would run at the exit of the device while the
// radio still runs.
ABle& TheAdapter() {
	alignas(ABle) static uint8 storage[sizeof(ABle)];
	static ABle* adapter = new (storage) ABle();
	return *adapter;
}


void BothRolesMain(void) {
	TEST_START("both roles");
	Bsp::Init();

	ABle& ble = TheAdapter();
	ble.onEvent = OnEvent;
	ResultStatus status = ble.SetParameters({ .deviceName = ownName });
	ExpectCount("SetParameters", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	RunFirstPart(ble);
	RunSecondPart(ble);

	ExpectCount("connections", tally.connections, 2U);
	ExpectCount("disconnections", tally.disconnections, 2U);
	ExpectCount("AdvertisingStopped", tally.advertisingStops, 1U);
	ExpectCount("other events", tally.otherEvents, 0U);

	TEST_PASS_AND_EXIT("both roles: one central and one peripheral connection, one AdvertisingStopped");
}


const bst_test_instance testBothRoles[] = {
	{
		.test_id = const_cast<char *>("both"),
		.test_main_f = BothRolesMain,
	},
	BSTEST_END_MARKER,
};


}


extern "C" {
struct bst_test_list *InstallBothRoles(struct bst_test_list *tests) {
	return bst_add_tests(tests, testBothRoles);
}

bst_test_install_t test_installers[] = {
	InstallBothRoles,
	nullptr,
};

int main(void) {
	bst_main();
	return 0;
}
}
