#include <Bsp.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

extern "C" {
#include "babblekit/testcase.h"
}


// The simulated peer: VHAL's BleAdapterZephyr as the peripheral, in one BabbleSim device. Each test id runs one scenario. The device counts
// the events of its links and checks each count and the order of the events. It returns from its test main when the scenario has ended.
namespace {


// The expected results of one scenario. Each count is exact: the device compares it with the count of the run.
struct Scenario {
	const char* testId;

	// The links the peer serves, one per round, and whether the bonds are kept.
	uint32 links;
	bool bonding;

	// The milliseconds the Disconnected callback sleeps after it has raised the event.
	uint32 slowDisconnectMs;

	// The first Connected callback calls Stop(); the adapter then starts again for the other rounds.
	bool stopInConnected;

	// After the rounds the main thread calls Stop() while the last Disconnected callback is still sleeping.
	bool stopFromMain;

	uint32 securityChanges;
	uint32 pairingFailures;
	uint32 passkeys;
	uint32 levelSubscriptions;
	uint32 plainSubscriptions;

	// The milliseconds the device keeps running after its checks. The bonds are written by a delayed work of the stack, and a device
	// that ends before it runs would leave no bond for the next run.
	uint32 settleMs;
};


// A bonded central subscribes in its first link only. In the later ones the host restores the subscription once the link is encrypted, so
// onSubscribe runs in each link. Without a bond the subscription ends with its link.
constexpr Scenario passScenario = { "pass", 20U, true, 0U, false, false, 20U, 0U, 0U, 20U, 0U, 0U };
constexpr Scenario failScenario = { "fail", 1U, true, 0U, false, false, 0U, 1U, 1U, 0U, 0U, 0U };
constexpr Scenario orderScenario = { "order", 3U, true, 500U, false, false, 3U, 0U, 0U, 3U, 0U, 0U };
constexpr Scenario bondScenario = { "bond", 6U, true, 0U, false, false, 6U, 0U, 0U, 6U, 0U, 0U };
constexpr Scenario nobondScenario = { "nobond", 3U, false, 0U, false, false, 3U, 0U, 0U, 1U, 0U, 0U };
// The link that Stop() ends in its Connected callback is one of the links: the central retries its round on a new one.
constexpr Scenario restartScenario = { "restart", 6U, true, 0U, true, false, 5U, 0U, 0U, 5U, 0U, 0U };
constexpr Scenario stopScenario = { "stop", 2U, true, 500U, false, true, 2U, 0U, 0U, 2U, 0U, 0U };
constexpr Scenario twoCentralsScenario = { "twocentrals", 10U, true, 300U, false, false, 10U, 0U, 0U, 10U, 0U, 0U };
constexpr Scenario subscribeScenario = { "subscribe", 20U, true, 0U, false, false, 0U, 0U, 0U, 0U, 20U, 0U };
constexpr Scenario bondStoreScenario = { "bond-store", 1U, true, 0U, false, false, 1U, 0U, 0U, 1U, 0U, 10000U };
// The subscription of the first run is stored with the bond, so the host restores it in this run, and onSubscribe runs once.
constexpr Scenario bondReuseScenario = { "bond-reuse", 1U, true, 0U, false, false, 1U, 0U, 0U, 1U, 0U, 0U };


ABle::Uuid serviceUuid = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";

// A notify-only value that needs an encrypted link. The central can subscribe to it only after pairing.
ABle::CharacteristicStatic<4> level(ABle::Uuid(0x2A6F), { .read = true, .notify = true });

ABle::Service service(serviceUuid);

// Two plain notify characteristics. The peer sends one value from inside onSubscribe, so the value must reach the central after the host
// has stored the subscription (the order test of the subscription change).
ABle::CharacteristicStatic<4> plainB(ABle::Uuid(0x2A70), { .read = true, .notify = true });
ABle::CharacteristicStatic<4> plainC(ABle::Uuid(0x2A74), { .read = true, .notify = true });
ABle *activeBle = nullptr;

K_SEM_DEFINE(connectedSem, 0, 1);
K_SEM_DEFINE(disconnectedSem, 0, 1);


// What the events of the run have counted, and the state of the link that the events show.
struct Tally {
	uint32 connections = 0U;
	uint32 disconnections = 0U;
	uint32 securityChanges = 0U;
	uint32 pairingFailures = 0U;
	uint32 passkeys = 0U;
	uint32 levelSubscriptions = 0U;
	uint32 plainBSubscriptions = 0U;
	uint32 plainCSubscriptions = 0U;

	// The calls of onSubscribe with false for both flags, and the ones that came when the link had already ended.
	uint32 subscriptionEnds = 0U;
	uint32 lateSubscriptionEnds = 0U;
	uint32 notifyRefusals = 0U;
	uint32 disconnectsDuringStop = 0U;
	ABle::ConnectionHandle link = ABle::invalidConnection;
	bool linked = false;
	bool stopping = false;
	bool stopped = false;
	bool stopInConnected = false;
	bool stoppedInCallback = false;
	uint32 slowDisconnectMs = 0U;

	// True while the adapter advertises for the next link. A link that ends restarts the advertising in its Disconnected callback while
	// links are left, as an application does. The port raises Disconnected only after the connection object is freed, so the start succeeds.
	bool advertising = false;
	uint32 linksLeft = 0U;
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

		case ABle::Event::ScanStopped:
			return "ScanStopped";

		case ABle::Event::MtuChanged:
			return "MtuChanged";

		case ABle::Event::SecurityChanged:
			return "SecurityChanged";

		case ABle::Event::PairingFailed:
			return "PairingFailed";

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
		TEST_FAIL("peer: %s is %u, expected %u", name, static_cast<unsigned int>(actual), static_cast<unsigned int>(expected));
	}
}


// The advertising of the scenario: connectable, with the service UUID, until a central connects.
ABle::AdvertisingConfig ServingConfig() {
	ABle::AdvertisingConfig config;
	config.durationMs = 0U;
	config.serviceUuids = &serviceUuid;
	config.serviceUuidCount = 1U;
	return config;
}


// Runs in the host task. Each event must come in its place: a link ends with Disconnected, and nothing but the restart follows a Stop().
void OnEvent(ABle::Event event, ABle::ConnectionHandle connection) {
	printk("EVENT %s %u\n", EventName(event), static_cast<unsigned int>(connection));

	if (tally.stopped) {
		TEST_FAIL("peer: %s after Stop() returned", EventName(event));
	}

	switch (event) {
		case ABle::Event::Connected: {
			if (tally.linked) {
				TEST_FAIL("peer: Connected while a link is up");
			}

			tally.linked = true;
			tally.link = connection;
			tally.connections++;
			tally.advertising = false;
			if (tally.stopInConnected && !tally.stoppedInCallback) {
				tally.stoppedInCallback = true;
				tally.stopping = true;
				ResultStatus stopStatus = activeBle->Stop();
				tally.stopping = false;
				tally.stopped = true;
				printk("STOP_IN_CALLBACK status %d\n", static_cast<int>(stopStatus));
				ExpectCount("Stop from the Connected callback", static_cast<uint32>(stopStatus), static_cast<uint32>(ResultStatus::ok));
				ExpectCount("disconnections during Stop()", tally.disconnectsDuringStop, 1U);
				k_sem_give(&connectedSem);
				return;
			}

			break;
		}

		case ABle::Event::MtuChanged: {
			if (!tally.linked) {
				TEST_FAIL("peer: MtuChanged with no link");
			}

			break;
		}

		case ABle::Event::SecurityChanged: {
			if (!tally.linked) {
				TEST_FAIL("peer: SecurityChanged with no link");
			}

			tally.securityChanges++;
			break;
		}

		case ABle::Event::PairingFailed: {
			if (!tally.linked) {
				TEST_FAIL("peer: PairingFailed with no link");
			}

			tally.pairingFailures++;
			break;
		}

		case ABle::Event::Disconnected: {
			if (!tally.linked) {
				TEST_FAIL("peer: Disconnected with no link");
			}

			tally.linked = false;
			tally.disconnections++;
			if (tally.stopping) {
				tally.disconnectsDuringStop++;
			}

			if (tally.linksLeft > 0U) {
				tally.linksLeft--;
				if (!tally.stopping && tally.linksLeft > 0U) {
					ResultStatus restarted = activeBle->StartAdvertising(ServingConfig());
					ExpectCount("StartAdvertising in the Disconnected callback", static_cast<uint32>(restarted),
						static_cast<uint32>(ResultStatus::ok));
					tally.advertising = true;
				}
			}

			k_sem_give(&disconnectedSem);
			if (tally.slowDisconnectMs > 0U) {
				k_sleep(K_MSEC(tally.slowDisconnectMs));
			}

			return;
		}

		default: {
			TEST_FAIL("peer: unexpected event %s", EventName(event));
		}
	}

	if (event == ABle::Event::Connected) {
		k_sem_give(&connectedSem);
	}
}


void OnPasskey(ABle::ConnectionHandle connection, uint32 passkey) {
	printk("PASSKEY %u %u\n", static_cast<unsigned int>(connection), static_cast<unsigned int>(passkey));
	tally.passkeys++;
}


// The end of a subscription, which comes with the end of its link and before the Disconnected event.
bool EndsSubscription(bool notify, bool indicate) {
	if (notify || indicate) {
		return false;
	}

	tally.subscriptionEnds++;
	if (!tally.linked) {
		tally.lateSubscriptionEnds++;
	}

	return true;
}


void OnLevelSubscribe(ABle::ConnectionHandle connection, bool notify, bool indicate) {
	printk("SUBSCRIBE level %u notify %d indicate %d\n", static_cast<unsigned int>(connection), notify ? 1 : 0, indicate ? 1 : 0);
	if (EndsSubscription(notify, indicate)) {
		return;
	}

	tally.levelSubscriptions++;
}


// Sends one value from inside onSubscribe, so the value must reach the central after the host has stored the subscription.
void SendOnSubscribe(const char *name, ABle::Characteristic& characteristic, ABle::ConnectionHandle connection, bool notify, bool indicate) {
	printk("SUBSCRIBE %s %u notify %d indicate %d\n", name, static_cast<unsigned int>(connection), notify ? 1 : 0, indicate ? 1 : 0);
	if (notify && activeBle != nullptr) {
		characteristic.Set<uint8>(static_cast<uint8>(connection + 1U));
		ResultStatus status = activeBle->Notify(characteristic);
		printk("SUBSCRIBE_NOTIFY %s status %d\n", name, static_cast<int>(status));
	}
}


void OnSubscribeB(ABle::ConnectionHandle connection, bool notify, bool indicate) {
	if (EndsSubscription(notify, indicate)) {
		return;
	}

	tally.plainBSubscriptions++;
	SendOnSubscribe("B", plainB, connection, notify, indicate);
}


void OnSubscribeC(ABle::ConnectionHandle connection, bool notify, bool indicate) {
	if (EndsSubscription(notify, indicate)) {
		return;
	}

	tally.plainCSubscriptions++;
	SendOnSubscribe("C", plainC, connection, notify, indicate);
}


// Stage 1: one adapter with no pairing. It is started, stopped and destroyed before the scenario's adapter starts.
void RunFirstAdapter() {
	ABle first;
	ResultStatus status = first.SetParameters({ .deviceName = "SimPeerOld", .ioCapability = ABle::IoCapability::None });
	ExpectCount("first adapter SetParameters", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	status = first.StartAdvertising({ .durationMs = 500 });
	ExpectCount("first adapter StartAdvertising", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	k_sleep(K_MSEC(1500));
	status = first.Stop();
	ExpectCount("first adapter Stop", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));
}


// The checks of the first link of the scenario: the RSSI is a value of the radio, and the transmit power is accepted in its range.
void CheckFirstLink(ABle& ble) {
	auto rssi = ble.GetRssi(tally.link);
	if (!rssi.IsOk() || *rssi > 0 || *rssi < -127) {
		TEST_FAIL("peer: RSSI of the first link is not a value of the radio");
	}

	ExpectCount("SetTxPower -8", static_cast<uint32>(ble.SetTxPower(-8)), static_cast<uint32>(ResultStatus::ok));
	ExpectCount("SetTxPower -127", static_cast<uint32>(ble.SetTxPower(-127)), static_cast<uint32>(ResultStatus::outOfRange));
}


// Serves the links of the scenario, one per round. Notifications go out until the central disconnects. A round whose link a Stop() in its
// Connected callback has ended is followed by the start of the adapter again.
void ServeRounds(ABle& ble, const Scenario& scenario) {
	bool firstLinkChecked = false;
	for (uint32 round = 1U; round <= scenario.links; round++) {
		if (!ble.IsStarted()) {
			ResultStatus restarted = ble.SetParameters(ble.GetParameters());
			ExpectCount("restart SetParameters", static_cast<uint32>(restarted), static_cast<uint32>(ResultStatus::ok));
			printk("RESTART SetParameters %d\n", static_cast<int>(restarted));
		}

		tally.stopped = false;
		k_sem_reset(&disconnectedSem);
		if (!tally.advertising) {
			ResultStatus advertising = ble.StartAdvertising(ServingConfig());
			ExpectCount("StartAdvertising", static_cast<uint32>(advertising), static_cast<uint32>(ResultStatus::ok));
			tally.advertising = true;
			printk("ROUND %u StartAdvertising %d\n", static_cast<unsigned int>(round), static_cast<int>(advertising));
		}

		if (k_sem_take(&connectedSem, K_SECONDS(60)) != 0) {
			TEST_FAIL("peer: no connection in round %u", static_cast<unsigned int>(round));
		}

		if (tally.stopped) {
			continue;
		}

		if (!firstLinkChecked) {
			CheckFirstLink(ble);
			firstLinkChecked = true;
		}

		bool ended = false;
		for (int index = 0; index < 600 && !ended; index++) {
			level.Set<uint8>(static_cast<uint8>(index));
			// busy and outOfMemory are the stack's flow control while a link is full: the value is not sent, and the next one is.
			ResultStatus notified = ble.Notify(level);
			if (notified != ResultStatus::ok && notified != ResultStatus::busy && notified != ResultStatus::outOfMemory) {
				tally.notifyRefusals++;
			}

			printk("NOTIFY %d status %d subscribed %d\n", index, static_cast<int>(notified), tally.levelSubscriptions > 0U ? 1 : 0);
			ended = k_sem_take(&disconnectedSem, K_MSEC(200)) == 0;
		}

		if (!ended) {
			TEST_FAIL("peer: the link of round %u did not end", static_cast<unsigned int>(round));
		}
	}
}


// Compares the counts of the run with the scenario. Every count is exact.
void CheckRun(const Scenario& scenario) {
	ExpectCount("connections", tally.connections, scenario.links);
	ExpectCount("disconnections", tally.disconnections, scenario.links);
	ExpectCount("SecurityChanged", tally.securityChanges, scenario.securityChanges);
	ExpectCount("PairingFailed", tally.pairingFailures, scenario.pairingFailures);
	ExpectCount("passkeys", tally.passkeys, scenario.passkeys);
	ExpectCount("level subscriptions", tally.levelSubscriptions, scenario.levelSubscriptions);
	ExpectCount("plain B subscriptions", tally.plainBSubscriptions, scenario.plainSubscriptions);
	ExpectCount("plain C subscriptions", tally.plainCSubscriptions, scenario.plainSubscriptions);
	ExpectCount("ends of subscriptions", tally.subscriptionEnds, scenario.levelSubscriptions + 2U * scenario.plainSubscriptions);
	ExpectCount("ends of subscriptions after Disconnected", tally.lateSubscriptionEnds, 0U);
	ExpectCount("notify refusals", tally.notifyRefusals, 0U);
	ExpectCount("links up at the end", tally.linked ? 1U : 0U, 0U);
	ExpectCount("disconnections during Stop()", tally.disconnectsDuringStop, scenario.stopInConnected ? 1U : 0U);
}


void RunScenario(const Scenario& scenario) {
	TEST_START("peer %s", scenario.testId);
	Bsp::Init();
	tally = Tally();
	tally.slowDisconnectMs = scenario.slowDisconnectMs;
	tally.stopInConnected = scenario.stopInConnected;
	tally.linksLeft = scenario.links;

	RunFirstAdapter();

	ABle ble;
	activeBle = &ble;
	service.AddCharacteristic(level);
	service.AddCharacteristic(plainB);
	service.AddCharacteristic(plainC);
	plainB.onSubscribe = OnSubscribeB;
	plainC.onSubscribe = OnSubscribeC;
	level.readSecurity = ABle::Security::Encrypted;
	level.onSubscribe = OnLevelSubscribe;
	ble.AddService(service);

	ble.onEvent = OnEvent;
	ble.onPasskeyDisplay = OnPasskey;

	ResultStatus status = ble.SetParameters({
		.deviceName = "SimPeer",
		.appearance = 0x0340,
		.bonding = scenario.bonding,
		.secureConnections = true,
		.mitm = false,
		.ioCapability = ABle::IoCapability::DisplayOnly
	});
	ExpectCount("SetParameters", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));

	ServeRounds(ble, scenario);

	if (scenario.stopFromMain) {
		int64 before = k_uptime_get();
		tally.stopping = true;
		status = ble.Stop();
		tally.stopping = false;
		int64 waited = k_uptime_get() - before;
		ExpectCount("Stop from the main thread", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));
		if (waited + 10 < static_cast<int64>(scenario.slowDisconnectMs)) {
			TEST_FAIL("peer: Stop() returned after %u ms, before the Disconnected callback that sleeps %u ms",
				static_cast<unsigned int>(waited), static_cast<unsigned int>(scenario.slowDisconnectMs));
		}
	} else {
		status = ble.Stop();
		ExpectCount("Stop", static_cast<uint32>(status), static_cast<uint32>(ResultStatus::ok));
	}

	CheckRun(scenario);
	k_sleep(K_MSEC(scenario.settleMs));
	TEST_PASS_AND_EXIT("peer %s: %u links as expected", scenario.testId, static_cast<unsigned int>(scenario.links));
}


}


void PeerPass(void) {
	RunScenario(passScenario);
}


void PeerFail(void) {
	RunScenario(failScenario);
}


void PeerOrder(void) {
	RunScenario(orderScenario);
}


void PeerBond(void) {
	RunScenario(bondScenario);
}


void PeerNoBond(void) {
	RunScenario(nobondScenario);
}


void PeerRestart(void) {
	RunScenario(restartScenario);
}


void PeerStop(void) {
	RunScenario(stopScenario);
}


void PeerTwoCentrals(void) {
	RunScenario(twoCentralsScenario);
}


void PeerSubscribe(void) {
	RunScenario(subscribeScenario);
}


void PeerBondStore(void) {
	RunScenario(bondStoreScenario);
}


void PeerBondReuse(void) {
	RunScenario(bondReuseScenario);
}


extern "C" {
const bst_test_instance testPeer[] = {
	{ .test_id = const_cast<char *>("pass"), .test_main_f = PeerPass },
	{ .test_id = const_cast<char *>("fail"), .test_main_f = PeerFail },
	{ .test_id = const_cast<char *>("order"), .test_main_f = PeerOrder },
	{ .test_id = const_cast<char *>("bond"), .test_main_f = PeerBond },
	{ .test_id = const_cast<char *>("nobond"), .test_main_f = PeerNoBond },
	{ .test_id = const_cast<char *>("restart"), .test_main_f = PeerRestart },
	{ .test_id = const_cast<char *>("stop"), .test_main_f = PeerStop },
	{ .test_id = const_cast<char *>("twocentrals"), .test_main_f = PeerTwoCentrals },
	{ .test_id = const_cast<char *>("subscribe"), .test_main_f = PeerSubscribe },
	{ .test_id = const_cast<char *>("bond-store"), .test_main_f = PeerBondStore },
	{ .test_id = const_cast<char *>("bond-reuse"), .test_main_f = PeerBondReuse },
	BSTEST_END_MARKER,
};

struct bst_test_list *InstallPeer(struct bst_test_list *tests) {
	return bst_add_tests(tests, testPeer);
}

bst_test_install_t test_installers[] = {
	InstallPeer,
	nullptr,
};

int main(void) {
	bst_main();
	return 0;
}
}
