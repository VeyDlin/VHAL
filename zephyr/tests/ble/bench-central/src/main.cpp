#include <Bsp.h>
#include <Adapter/Port/Zephyr/BleAdapterZephyr.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/byteorder.h>
#include <new>

extern "C" {
#include "babblekit/sync.h"
#include "babblekit/testcase.h"
}


// Bench central: the BleAdapterZephyr client against the plain Zephyr peer in bench/peer. Each check prints PASS or FAIL.
namespace {
// The adapter lives until the device ends, in storage that is never destroyed: a destructor would run at the exit of the device while the
// radio still runs.
alignas(ABle) uint8 adapterStorage[sizeof(ABle)];
ABle& adapter = *new (adapterStorage) ABle();
ABle::RemoteService services[16];
ABle::RemoteCharacteristic characteristics[12];
ABle::RemoteDescriptor descriptors[8];
uint8 buffer[256];
uint8 value[20];

k_sem connectedSem;
k_sem disconnectedSem;
k_sem failedSem;
k_sem cancelledSem;
k_sem completionSem;
k_sem notifySem;
k_sem indicateSem;

ABle::ConnectionHandle handle = 0;
ResultStatus lastStatus = ResultStatus::ok;
uint16 lastCount = 0;
uint32 callbacks = 0;
uint32 failures = 0;
uint32 checks = 0;
uint32 notifyNext = 0;
uint32 notifyTarget = 0;
bool notifyBroken = false;
bool notifyAfterUnsubscribe = false;
bool unsubscribed = false;
uint32 indicateNext = 0;
uint32 notifyCount = 0;
uint32 indicateCount = 0;
bool sawConnectFailed = false;
bool sawCancelled = false;
uint32 scanStops = 0;
uint8 longBuffer[600];
ABle::RemoteService oddService[1];
ABle::RemoteCharacteristic oddCharacteristics[2];
bool connected = false;

ABle::Address peer;
ABle::Address unknownPeer;


void Check(bool condition, const char *name) {
	checks++;
	if (condition) {
		printk("CENTRAL PASS %s\n", name);
	} else {
		printk("CENTRAL FAIL %s\n", name);
		failures++;
	}
}


bool WaitSem(k_sem& semaphore, uint32 milliseconds) {
	return k_sem_take(&semaphore, K_MSEC(milliseconds)) == 0;
}


// The completion of a count or a status callback: the status and the count are kept for the check.
void OnCount(ResultStatus status, uint16 count) {
	lastStatus = status;
	lastCount = count;
	callbacks++;
	k_sem_give(&completionSem);
}


void OnDone(ResultStatus status) {
	lastStatus = status;
	callbacks++;
	k_sem_give(&completionSem);
}


// The completion of the unsubscription that ends the notifications under test: from here on, no value may arrive.
void OnUnsubscribeDone(ResultStatus status) {
	unsubscribed = true;
	OnDone(status);
}


void OnEvent(ABle::Event event, ABle::ConnectionHandle connection) {
	switch (event) {
		case ABle::Event::Connected:
			handle = connection;
			connected = true;
			k_sem_give(&connectedSem);
			break;

		case ABle::Event::Disconnected:
			connected = false;
			k_sem_give(&disconnectedSem);
			break;

		case ABle::Event::ScanStopped:
			scanStops++;
			break;

		case ABle::Event::ConnectFailed:
			sawConnectFailed = true;
			k_sem_give(&failedSem);
			break;

		case ABle::Event::ConnectCancelled:
			sawCancelled = true;
			k_sem_give(&cancelledSem);
			break;

		default:
			break;
	}
}


void OnNotifyValue(ABle::ConnectionHandle /*connection*/, std::span<const uint8> data, bool indication) {
	if (data.size() != 4) {
		notifyBroken = true;
		return;
	}

	uint32 seq = sys_get_le32(data.data());
	if (indication) {
		if (seq != indicateNext) {
			notifyBroken = true;
		}

		indicateNext++;
		indicateCount++;
		if (indicateNext == 20U) {
			k_sem_give(&indicateSem);
		}

		return;
	}

	if (unsubscribed) {
		notifyAfterUnsubscribe = true;
	}

	if (seq != notifyNext) {
		notifyBroken = true;
	}

	notifyNext++;
	notifyCount++;
	if (notifyNext == notifyTarget) {
		k_sem_give(&notifySem);
	}
}


void OnIndicationFlagCheck(ABle::ConnectionHandle connection, std::span<const uint8> data, bool indication) {
	if (!indication) {
		notifyBroken = true;
	}

	OnNotifyValue(connection, data, indication);
}


void OnNotifyNotInd(ABle::ConnectionHandle connection, std::span<const uint8> data, bool indication) {
	if (indication) {
		notifyBroken = true;
	}

	OnNotifyValue(connection, data, indication);
}


bool Connect(const ABle::Address& target, uint32 timeoutMs) {
	ABle::ConnectConfig config = {};
	config.timeoutMs = timeoutMs;
	return adapter.Connect(target, config) == ResultStatus::ok;
}


bool ConnectPeer() {
	if (connected) {
		return true;
	}

	k_sem_reset(&connectedSem);
	if (!Connect(peer, 20000U)) {
		return false;
	}

	return WaitSem(connectedSem, 25000U) && connected;
}


bool WaitDisconnected() {
	return WaitSem(disconnectedSem, 20000U);
}


// Clears the disconnection counts of earlier connections, so that the next wait sees only the one it starts.
void ResetDisconnected() {
	k_sem_reset(&disconnectedSem);
}


// Ends the connection, if there is one, by the peer's command, so that the next test starts without a connection.
void ForceDisconnect() {
	if (!connected) {
		return;
	}

	ResetDisconnected();
	value[0] = 1;
	adapter.WriteCharacteristicWithoutResponse(handle, characteristics[7], std::span<const uint8>(value, 1));
	WaitDisconnected();
}


// Sends a control command with a write without response. The peer's first byte picks the command.
bool Control(uint8 command) {
	ABle::RemoteCharacteristic& control = characteristics[7];
	value[0] = command;
	ResultStatus status = adapter.WriteCharacteristicWithoutResponse(handle, control, std::span<const uint8>(value, 1));
	printk("CENTRAL control %u status %d\n", command, static_cast<int>(status));
	return status == ResultStatus::ok;
}


// Sends the arm command, and retries while the queued writes fill the share of the ATT pool.
bool ArmWithRetry() {
	ResultStatus status = ResultStatus::outOfMemory;
	uint32 attempts = 0;
	while (status == ResultStatus::outOfMemory && attempts < 2000U) {
		value[0] = 1;
		status = adapter.WriteCharacteristicWithoutResponse(handle, characteristics[7], std::span<const uint8>(value, 1));
		if (status == ResultStatus::outOfMemory) {
			attempts++;
			k_sleep(K_MSEC(5));
		}
	}

	printk("CENTRAL arm status %d attempts %u\n", static_cast<int>(status), attempts);
	return status == ResultStatus::ok;
}


// Runs one operation that is in flight when the peer disconnects. The check: the completion comes once, with noConnection.
void InFlightCase(const char *name, ResultStatus (*start)()) {
	if (!ConnectPeer()) {
		Check(false, name);
		return;
	}

	callbacks = 0;
	ResetDisconnected();
	Control(1);
	ResultStatus started = start();
	if (started != ResultStatus::ok) {
		printk("CENTRAL %s start %d\n", name, static_cast<int>(started));
		Check(false, name);
		WaitDisconnected();
		return;
	}

	bool completed = WaitSem(completionSem, 20000U);
	k_sleep(K_MSEC(300));
	Check(completed && callbacks == 1U && lastStatus == ResultStatus::noConnection, name);
	WaitDisconnected();
}


ResultStatus StartReadInFlight() {
	return adapter.ReadCharacteristic(handle, characteristics[0], buffer, OnCount);
}


ResultStatus StartWriteInFlight() {
	return adapter.WriteCharacteristic(handle, characteristics[3], std::span<const uint8>(value, 20), OnDone);
}


ResultStatus StartDiscoverInFlight() {
	return adapter.DiscoverServices(handle, services, OnCount);
}


ResultStatus StartDiscoverCharInFlight() {
	return adapter.DiscoverCharacteristics(handle, services[0], characteristics, OnCount);
}


ResultStatus StartSubscribeInFlight() {
	return adapter.Subscribe(handle, characteristics[5], false, OnDone);
}


ResultStatus StartUnsubscribeInFlight() {
	return adapter.Unsubscribe(handle, characteristics[5], OnDone);
}


// The state of a stop inside a completion: the read that was in flight, the stop, and a call from the completion that the stop raised.
ResultStatus innerStart = ResultStatus::error;
ResultStatus innerStop = ResultStatus::error;
ResultStatus innerCall = ResultStatus::ok;
ResultStatus endedStatus = ResultStatus::ok;
uint32 endedReads = 0;
bool endedInsideStop = false;


void OnEndedRead(ResultStatus status, uint16 /*count*/) {
	endedReads++;
	endedStatus = status;
	innerCall = adapter.StopScan();
}


// Runs in the host's own thread, so the host reports the end of the connection only after this function has returned.
void OnReadThenStop(ResultStatus /*status*/, uint16 /*count*/) {
	innerStart = adapter.ReadCharacteristic(handle, characteristics[0], buffer, OnEndedRead);
	innerStop = adapter.Stop();
	endedInsideStop = endedReads == 1U && !connected;
	k_sem_give(&completionSem);
}


bool StartAgain() {
	ABle::Parameters parameters = adapter.GetParameters();
	return adapter.SetParameters(parameters) == ResultStatus::ok;
}


// Connects, subscribes, and stops the adapter in the completion of a read while the next read is in flight. Then the adapter starts again.
bool StopInCompletion() {
	if (!ConnectPeer()) {
		printk("CENTRAL detail no connection before the stop\n");
		return false;
	}

	k_sem_reset(&completionSem);
	if (adapter.Subscribe(handle, characteristics[6], true, OnDone) != ResultStatus::ok || !WaitSem(completionSem, 10000U) || lastStatus != ResultStatus::ok) {
		printk("CENTRAL detail no subscription before the stop, status %d\n", static_cast<int>(lastStatus));
		return false;
	}

	endedReads = 0;
	endedInsideStop = false;
	if (adapter.ReadCharacteristic(handle, characteristics[0], buffer, OnReadThenStop) != ResultStatus::ok || !WaitSem(completionSem, 10000U)) {
		return false;
	}

	k_sleep(K_MSEC(200));
	printk("CENTRAL detail start %d stop %d inside %d reads %u status %d call %d\n", static_cast<int>(innerStart), static_cast<int>(innerStop),
		endedInsideStop ? 1 : 0, endedReads, static_cast<int>(endedStatus), static_cast<int>(innerCall));
	return innerStart == ResultStatus::ok && innerStop == ResultStatus::ok && endedInsideStop && endedReads == 1U
		&& endedStatus == ResultStatus::noConnection && innerCall == ResultStatus::noInit && !adapter.IsStarted() && StartAgain();
}


void OnScan(const ABle::ScanResult& /*result*/) {
}


bool ReadOdd(uint8 index, std::span<uint8> target) {
	k_sem_reset(&completionSem);
	lastStatus = ResultStatus::error;
	return adapter.ReadCharacteristic(handle, oddCharacteristics[index], target, OnCount) == ResultStatus::ok && WaitSem(completionSem, 8000U);
}


// Peers that do not play by the rules, and calls that are refused.
void RunOddChecks() {
	k_sem_reset(&completionSem);
	Check(adapter.DiscoverService(handle, ABle::Uuid(0xFFE0), oddService, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok && lastCount == 1U, "the service with the odd values");
	Check(adapter.DiscoverCharacteristics(handle, oddService[0], oddCharacteristics, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok && lastCount == 2U, "the odd values");
	Check(ReadOdd(1, buffer) && lastStatus == ResultStatus::ok && lastCount == 44U, "a value of full parts, with an error past its end");
	bool ended = ReadOdd(0, buffer);
	printk("CENTRAL detail endless read ended %d status %d count %u\n", ended ? 1 : 0, static_cast<int>(lastStatus), lastCount);
	Check(ended && lastStatus == ResultStatus::bufferOverflow && lastCount == 256U, "a value without an end stops at the buffer");
	Check(ReadOdd(0, longBuffer) && lastStatus == ResultStatus::bufferOverflow && lastCount == 512U, "a value without an end stops at the limit of the protocol");
	if (!ended) {
		ResetDisconnected();
		adapter.Disconnect(handle);
		WaitDisconnected();
		ConnectPeer();
	}

	uint32 refused = 0;
	while (refused < 6U) {
		k_sem_reset(&completionSem);
		ResultStatus status = adapter.Subscribe(handle, characteristics[5], false, OnDone);
		if (status != ResultStatus::ok || !WaitSem(completionSem, 10000U) || lastStatus != ResultStatus::ok) {
			printk("CENTRAL detail subscribe %u call %d completion %d\n", refused, static_cast<int>(status), static_cast<int>(lastStatus));
			break;
		}

		Control(2);
		k_sleep(K_MSEC(300));
		if (adapter.Unsubscribe(handle, characteristics[5], OnDone) != ResultStatus::ok || !WaitSem(completionSem, 10000U) || lastStatus != ResultStatus::accessError) {
			break;
		}

		Control(3);
		k_sleep(K_MSEC(300));
		refused++;
	}

	Check(refused == 6U, "six refused unsubscribes leave the table free");

	ABle::Parameters other = adapter.GetParameters();
	other.appearance = 0x0341;
	Check(adapter.SetParameters(other) == ResultStatus::busy && adapter.GetParameters().appearance != 0x0341, "SetParameters on a started radio changes nothing");
}


// A scan that its duration ends, and one that the application ends.
void RunScanChecks() {
	scanStops = 0;
	Check(adapter.StartScan({ .durationMs = 300 }, OnScan) == ResultStatus::ok, "scan with a duration");
	k_sleep(K_MSEC(600));
	Check(scanStops == 1U, "the duration raises ScanStopped once");
	Check(adapter.StartScan({ .durationMs = 300 }, OnScan) == ResultStatus::ok && adapter.StopScan() == ResultStatus::ok, "the next scan starts and stops");
	k_sleep(K_MSEC(600));
	Check(scanStops == 1U, "a scan that the application stops raises nothing");
}


// Writes until the adapter refuses, and stops it before the writes are sent. Returns the count of the writes, or 0 when a step failed.
uint32 StopWithFullPool() {
	if (!ConnectPeer()) {
		return 0U;
	}

	uint32 taken = 0;
	value[0] = 0;
	while (taken < 100U && adapter.WriteCharacteristicWithoutResponse(handle, characteristics[4], std::span<const uint8>(value, 20)) == ResultStatus::ok) {
		taken++;
	}

	printk("CENTRAL detail writes before the stop %u\n", taken);
	return (taken < 100U && adapter.Stop() == ResultStatus::ok && StartAgain()) ? taken : 0U;
}


// The methods that the client shares with the other roles, a scan next to a connect attempt, and the stops.
void RunSharedChecks() {
	auto address = adapter.GetPeerAddress(handle);
	Check(address.IsOk() && address->address.bytes[0] == 0xC1 && address->address.bytes[5] == 0x01, "the peer's address");
	auto mtu = adapter.GetMtu(handle);
	Check(mtu.IsOk() && *mtu >= 23U, "the MTU of the connection");

	RunOddChecks();
	ResetDisconnected();
	Check(adapter.Disconnect(handle) == ResultStatus::ok && WaitDisconnected() && !connected, "disconnect by this device");
	Check(adapter.Disconnect(handle) == ResultStatus::noConnection, "a second disconnect: noConnection");

	RunScanChecks();
	Check(adapter.StartScan(ABle::ScanConfig{}, OnScan) == ResultStatus::ok, "scan starts");
	ResultStatus status = adapter.Connect(unknownPeer, ABle::ConnectConfig{ .timeoutMs = 1000U });
	printk("CENTRAL detail connect during a scan %d\n", static_cast<int>(status));
	Check(status == ResultStatus::busy, "connect while a scan runs: busy");
	Check(adapter.StopScan() == ResultStatus::ok, "scan stops");

	k_sem_reset(&cancelledSem);
	Check(Connect(unknownPeer, 10000U), "connect after the scan starts");
	status = adapter.StartScan(ABle::ScanConfig{}, OnScan);
	printk("CENTRAL detail scan during an attempt %d\n", static_cast<int>(status));
	Check(status == ResultStatus::busy, "scan while an attempt runs: busy");
	k_sleep(K_MSEC(300));

	Check(adapter.Stop() == ResultStatus::ok && k_sem_count_get(&cancelledSem) == 1U, "stop during an attempt raises ConnectCancelled before it returns");
	Check(StartAgain() && ConnectPeer(), "start and connect after that stop");

	callbacks = 0;
	k_sem_reset(&completionSem);
	Check(adapter.ReadCharacteristic(handle, characteristics[0], buffer, OnCount) == ResultStatus::ok && adapter.Stop() == ResultStatus::ok
		&& callbacks == 1U && lastStatus == ResultStatus::noConnection && !connected, "stop from another thread ends a read and the connection");
	Check(StartAgain(), "start after that stop");

	// The buffers of the writes that a stop drops belong to the next connection again, so each round takes as many writes as the first one.
	uint32 writes = StopWithFullPool();
	uint32 sameWrites = 0;
	while (writes > 0U && sameWrites < 3U && StopWithFullPool() == writes) {
		sameWrites++;
	}

	Check(sameWrites == 3U, "the buffers of writes that a stop drops come back");

	// More rounds than there are places for a subscription, and one connection object: whatever a round leaves behind fails a later one.
	uint32 rounds = 0;
	while (rounds < 6U && StopInCompletion()) {
		rounds++;
	}

	Check(rounds == 6U, "stop in a completion, start and connect again, six times");
	Check(ConnectPeer(), "connect after the stops");
	k_sem_reset(&completionSem);
	Check(adapter.ReadCharacteristic(handle, characteristics[0], buffer, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok && lastCount == 4U, "read after the stops");
}


void Run() {
	k_sem_init(&connectedSem, 0, 10);
	k_sem_init(&disconnectedSem, 0, 10);
	k_sem_init(&failedSem, 0, 10);
	k_sem_init(&cancelledSem, 0, 10);
	k_sem_init(&completionSem, 0, 10);
	k_sem_init(&notifySem, 0, 10);
	k_sem_init(&indicateSem, 0, 10);
	peer.type = ABle::AddressType::Random;
	peer.address.bytes[0] = 0xC1;
	peer.address.bytes[5] = 0x01;
	unknownPeer = peer;
	unknownPeer.address.bytes[5] = 0x99;
	adapter.onEvent = OnEvent;

	ABle::Parameters parameters;
	Check(adapter.SetParameters(parameters) == ResultStatus::ok, "start");

	// Connection and discovery.
	Check(ConnectPeer(), "connect");
	Check(adapter.DiscoverServices(handle, services, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "services with a span of 16");
	uint16 serviceCount = lastCount;
	printk("CENTRAL services %u\n", serviceCount);
	Check(serviceCount >= 3U && serviceCount < 16U, "service count");

	Check(adapter.DiscoverServices(handle, std::span<ABle::RemoteService>(services, serviceCount - 1U), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::bufferOverflow && lastCount == serviceCount - 1U,
		"services with a span one too small: bufferOverflow, span count");

	Check(adapter.DiscoverServices(handle, std::span<ABle::RemoteService>(services, serviceCount), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok && lastCount == serviceCount, "services with the exact span");

	uint16 serviceIndex = 0;
	for (uint16 index = 0; index < serviceCount; index++) {
		if (services[index].uuid == ABle::Uuid(0xFFF0)) {
			serviceIndex = index;
		}
	}

	ABle::RemoteService service = services[serviceIndex];
	Check(service.uuid == ABle::Uuid(0xFFF0), "service 0xFFF0 found");

	Check(adapter.DiscoverService(handle, ABle::Uuid(0xFFF0), std::span<ABle::RemoteService>(services, 1), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok && lastCount == 1U, "service by uuid, exact span");

	Check(adapter.DiscoverCharacteristics(handle, service, std::span<ABle::RemoteCharacteristic>(characteristics, 8), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok && lastCount == 8U, "characteristics, exact span");

	bool chainOk = true;
	for (uint8 index = 0; index < 7; index++) {
		chainOk = chainOk && (characteristics[index].endHandle == characteristics[index + 1].declarationHandle - 1U);
	}

	chainOk = chainOk && (characteristics[7].endHandle == service.endHandle);
	Check(chainOk, "characteristic end handles chain");
	Check(characteristics[5].properties.notify && characteristics[6].properties.indicate, "notify and indicate properties");
	Check(characteristics[4].properties.writeWithoutResponse && characteristics[3].properties.write && characteristics[3].properties.read,
		"write properties");

	Check(adapter.DiscoverCharacteristics(handle, service, std::span<ABle::RemoteCharacteristic>(characteristics, 5), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::bufferOverflow && lastCount == 5U
		&& characteristics[4].endHandle == characteristics[5].declarationHandle - 1U, "characteristics, span too small");

	Check(adapter.DiscoverCharacteristics(handle, service, std::span<ABle::RemoteCharacteristic>(characteristics, 8), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok && lastCount == 8U, "characteristics again for the descriptors");

	Check(adapter.DiscoverDescriptors(handle, characteristics[5], descriptors, OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok && characteristics[5].clientConfigurationHandle != 0U,
		"descriptors find the client configuration");

	Check(adapter.DiscoverDescriptors(handle, characteristics[5], std::span<ABle::RemoteDescriptor>(descriptors, 0), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::bufferOverflow && lastCount == 0U
		&& characteristics[5].clientConfigurationHandle != 0U, "descriptors with a zero span: overflow, configuration still found");

	Check(adapter.DiscoverDescriptors(handle, characteristics[0], descriptors, OnCount) == ResultStatus::notExist, "descriptors after a last handle: notExist");
	Check(adapter.DiscoverDescriptors(handle, characteristics[6], descriptors, OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok && characteristics[6].clientConfigurationHandle != 0U,
		"descriptors find the indication configuration");

	// Reads and writes.
	Check(adapter.ReadCharacteristic(handle, characteristics[0], buffer, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok && lastCount == 4U && buffer[0] == 'A' && buffer[3] == 'D', "read a constant value");

	Check(adapter.ReadCharacteristic(handle, characteristics[1], buffer, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok && lastCount == 200U, "read a value of 200 bytes");
	bool longOk = true;
	for (uint16 index = 0; index < 200U; index++) {
		longOk = longOk && (buffer[index] == static_cast<uint8>(index));
	}

	Check(longOk, "long value is whole and in order");

	Check(adapter.ReadCharacteristic(handle, characteristics[1], std::span<uint8>(buffer, 100), OnCount) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::bufferOverflow && lastCount == 100U, "long value, buffer of 100: bufferOverflow");

	Check(adapter.ReadCharacteristic(handle, characteristics[2], buffer, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok && lastCount == 0U, "empty value");

	for (uint8 index = 0; index < 20; index++) {
		value[index] = static_cast<uint8>(0x40U + index);
	}

	Check(adapter.WriteCharacteristic(handle, characteristics[3], std::span<const uint8>(value, 20), OnDone) == ResultStatus::ok
		&& WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok, "write with response");
	Check(adapter.ReadCharacteristic(handle, characteristics[3], buffer, OnCount) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok && lastCount == 20U && buffer[0] == 0x40U && buffer[19] == 0x53U, "read back the written value");

	uint32 sent = 0;
	uint32 retries = 0;
	for (uint8 seq = 0; seq < 50; seq++) {
		value[0] = seq;
		for (uint8 index = 1; index < 20; index++) {
			value[index] = 0x55U;
		}

		ResultStatus status = ResultStatus::outOfMemory;
		uint32 attempts = 0;
		while (status == ResultStatus::outOfMemory && attempts < 2000U) {
			status = adapter.WriteCharacteristicWithoutResponse(handle, characteristics[4], std::span<const uint8>(value, 20));
			if (status == ResultStatus::outOfMemory) {
				retries++;
				attempts++;
				k_sleep(K_MSEC(5));
			}
		}

		if (status == ResultStatus::ok) {
			sent++;
		}
	}

	printk("CENTRAL W5 sent %u retries %u\n", sent, retries);
	Check(sent == 50U, "50 writes without response were queued");
	k_sleep(K_MSEC(1500));

	// Notifications: 200 numbered values, in order.
	characteristics[5].onNotify = OnNotifyNotInd;
	notifyNext = 0;
	notifyTarget = 200U;
	notifyBroken = false;
	notifyCount = 0;
	Check(adapter.Subscribe(handle, characteristics[5], false, OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "subscribe to notifications");
	Check(WaitSem(notifySem, 30000U) && !notifyBroken && notifyCount == 200U, "200 notifications in order, none lost or doubled");

	// Indications: 20 numbered values, each confirmed.
	characteristics[6].onNotify = OnIndicationFlagCheck;
	indicateNext = 0;
	indicateCount = 0;
	notifyBroken = false;
	Check(adapter.Subscribe(handle, characteristics[6], true, OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "subscribe to indications");
	Check(WaitSem(indicateSem, 30000U) && !notifyBroken && indicateCount == 20U, "20 indications in order, indication flag set");

	// Unsubscribe from notifications: it completes, and nothing arrives after the completion.
	Check(adapter.Unsubscribe(handle, characteristics[5], OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "unsubscribe completes with ok");
	k_sleep(K_MSEC(500));

	// A subscription again: it receives values, then unsubscribes; nothing arrives after the completion.
	notifyNext = 0;
	notifyTarget = 10U;
	notifyCount = 0;
	notifyBroken = false;
	notifyAfterUnsubscribe = false;
	unsubscribed = false;
	Check(adapter.Subscribe(handle, characteristics[5], false, OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "subscribe again");
	Check(WaitSem(notifySem, 20000U), "ten notifications after the new subscription");
	Check(adapter.Unsubscribe(handle, characteristics[5], OnUnsubscribeDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "unsubscribe after ten values");
	k_sleep(K_MSEC(1500));
	Check(!notifyAfterUnsubscribe && !notifyBroken, "nothing arrives after the unsubscribe completed");

	// A refused clear: the peer answers the configuration write with an error. The completion comes, with the ATT status.
	notifyNext = 0;
	notifyTarget = 1000000U;
	notifyBroken = false;
	unsubscribed = false;
	notifyAfterUnsubscribe = false;
	Check(adapter.Subscribe(handle, characteristics[5], false, OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "subscribe before the refusal");
	Check(Control(2), "peer told to refuse the configuration");
	k_sleep(K_MSEC(300));
	callbacks = 0;
	Check(adapter.Unsubscribe(handle, characteristics[5], OnDone) == ResultStatus::ok && WaitSem(completionSem, 15000U)
		&& callbacks == 1U && lastStatus == ResultStatus::accessError, "unsubscribe refused by the peer: one completion, accessError");
	printk("CENTRAL detail refusal status %d callbacks %u\n", static_cast<int>(lastStatus), callbacks);
	k_sleep(K_MSEC(500));
	Check(Control(3), "peer told to allow the configuration");
	k_sleep(K_MSEC(300));
	Check(adapter.Subscribe(handle, characteristics[5], false, OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& lastStatus == ResultStatus::ok, "subscribe again after the refused clear");
	callbacks = 0;
	Check(adapter.Unsubscribe(handle, characteristics[5], OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
		&& callbacks == 1U && lastStatus == ResultStatus::ok, "unsubscribe after the peer allows it again");
	k_sleep(K_MSEC(300));

	// Operations in flight when the peer disconnects: each completes once, with noConnection.
	InFlightCase("read in flight at a disconnect: noConnection once", StartReadInFlight);
	InFlightCase("write in flight at a disconnect: noConnection once", StartWriteInFlight);
	InFlightCase("discovery in flight at a disconnect: noConnection once", StartDiscoverInFlight);
	InFlightCase("characteristic discovery in flight at a disconnect: noConnection once", StartDiscoverCharInFlight);
	InFlightCase("subscribe in flight at a disconnect: noConnection once", StartSubscribeInFlight);

	// Unsubscribe in flight: subscribed first, then the peer disconnects during the clear.
	if (ConnectPeer()) {
		Check(adapter.Subscribe(handle, characteristics[5], false, OnDone) == ResultStatus::ok && WaitSem(completionSem, 10000U)
			&& lastStatus == ResultStatus::ok, "subscribe before the disconnect in an unsubscribe");
		callbacks = 0;
		ResetDisconnected();
		Control(1);
		Check(adapter.Unsubscribe(handle, characteristics[5], OnDone) == ResultStatus::ok && WaitSem(completionSem, 20000U)
			&& callbacks == 1U && lastStatus == ResultStatus::noConnection, "unsubscribe in flight at a disconnect: noConnection once");
		k_sleep(K_MSEC(300));
		WaitDisconnected();
	} else {
		Check(false, "subscribe before the disconnect in an unsubscribe");
	}

	// Connect timeout with no peer, and a cancel.
	ForceDisconnect();
	Check(adapter.Connect(unknownPeer, ABle::ConnectConfig{ .timeoutMs = 1000U }) == ResultStatus::ok, "connect to no peer starts");
	Check(WaitSem(failedSem, 8000U) && !sawCancelled, "connect timeout raises ConnectFailed");

	Check(adapter.Connect(unknownPeer, ABle::ConnectConfig{ .timeoutMs = 10000U }) == ResultStatus::ok, "connect to no peer starts again");
	k_sleep(K_MSEC(500));
	Check(adapter.CancelConnect() == ResultStatus::ok, "cancel returns ok");
	Check(WaitSem(cancelledSem, 5000U), "cancel raises ConnectCancelled");

	// Busy: a second operation while one runs, and a second connect while an attempt runs.
	Check(ConnectPeer(), "connect for the busy checks");
	Check(adapter.DiscoverServices(handle, services, OnCount) == ResultStatus::ok, "discovery starts");
	Check(adapter.ReadCharacteristic(handle, characteristics[0], buffer, OnCount) == ResultStatus::busy, "second operation while one runs: busy");
	Check(WaitSem(completionSem, 10000U) && lastStatus == ResultStatus::ok, "first discovery completes ok");
	ForceDisconnect();
	Check(adapter.Connect(unknownPeer, ABle::ConnectConfig{ .timeoutMs = 3000U }) == ResultStatus::ok, "connect attempt starts");
	Check(adapter.Connect(unknownPeer, ABle::ConnectConfig{ .timeoutMs = 3000U }) == ResultStatus::busy, "second connect while an attempt runs: busy");
	Check(WaitSem(failedSem, 8000U), "that attempt ends with ConnectFailed");

	// 100 rounds: queue writes without response, disconnect, connect again.
	uint32 roundsOk = 0;
	// The arm goes first: the peer then ends the link while the writes that follow are still queued, so the writes of the connection
	// are pending at its end, and the count of the connection must be cleared by that end.
	for (uint32 round = 0; round < 100U; round++) {
		if (!ConnectPeer()) {
			break;
		}

		ResetDisconnected();
		bool armed = ArmWithRetry();
		for (uint8 seq = 0; seq < 5; seq++) {
			value[0] = seq;
			(void)adapter.WriteCharacteristicWithoutResponse(handle, characteristics[4], std::span<const uint8>(value, 20));
		}

		bool gone = WaitDisconnected();
		if (armed && gone) {
			roundsOk++;
		}
	}

	Check(roundsOk == 100U, "100 rounds of queued writes and disconnects");

	// After the rounds: a full set of writes without response goes through.
	Check(ConnectPeer(), "connect after the rounds");
	sent = 0;
	retries = 0;
	for (uint8 seq = 0; seq < 50; seq++) {
		value[0] = seq;
		ResultStatus status = ResultStatus::outOfMemory;
		uint32 attempts = 0;
		while (status == ResultStatus::outOfMemory && attempts < 2000U) {
			status = adapter.WriteCharacteristicWithoutResponse(handle, characteristics[4], std::span<const uint8>(value, 20));
			if (status == ResultStatus::outOfMemory) {
				retries++;
				attempts++;
				k_sleep(K_MSEC(5));
			}
		}

		if (status == ResultStatus::ok) {
			sent++;
		}
	}

	printk("CENTRAL W5 after rounds sent %u retries %u\n", sent, retries);
	Check(sent == 50U, "a full set of writes without response after 100 rounds");
	k_sleep(K_MSEC(1500));

	RunSharedChecks();
	printk("CENTRAL RESULT failures %u\n", failures);
}
}


// The simulator starts the device with -testid=central, and the test's main runs the central. The central passes when every check
// passed. It sends the sync after its last check, so the bench peer can check the links and the writes it counted.
void CentralMain() {
	TEST_START("bench central");
	Bsp::Init();
	if (bk_sync_init() != 0) {
		TEST_FAIL("bench central: the sync channel did not open");
	}

	Run();
	bk_sync_send();
	if (failures != 0) {
		TEST_FAIL("bench central: %u of %u checks failed", static_cast<unsigned int>(failures), static_cast<unsigned int>(checks));
	}

	TEST_PASS_AND_EXIT("bench central: %u checks passed", static_cast<unsigned int>(checks));
}


const bst_test_instance testCentral[] = {
	{
		.test_id = const_cast<char *>("central"),
		.test_main_f = CentralMain,
	},
	BSTEST_END_MARKER,
};

struct bst_test_list *InstallCentral(struct bst_test_list *tests) {
	return bst_add_tests(tests, testCentral);
}


extern "C" {
bst_test_install_t test_installers[] = {
	InstallCentral,
	nullptr,
};

int main(void) {
	bst_main();
	return 0;
}
}
