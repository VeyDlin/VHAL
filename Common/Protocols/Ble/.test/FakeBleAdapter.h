#pragma once
#include <VHAL.h>
#include <Adapter/BleAdapter.h>
#include <Utilities/Callback/Function.h>
#include <Protocols/Ble/AdvertisingDataBuilder.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <span>
#include <thread>
#include <vector>


// The host task of a fake radio: one thread that runs the completions and the events of the link in the order they were posted, as the
// host task of a radio does. The fakes of a link post to it, and it never runs a callback of its own caller.
class FakeHostTask {
public:
	FakeHostTask() : worker(&FakeHostTask::Loop, this) { }
	FakeHostTask(const FakeHostTask&) = delete;
	FakeHostTask& operator=(const FakeHostTask&) = delete;


	~FakeHostTask() {
		{
			std::lock_guard<std::mutex> lock(mutex);
			stopping = true;
		}

		ready.notify_all();
		worker.join();
	}


	void Post(std::function<void()> action) {
		{
			std::lock_guard<std::mutex> lock(mutex);
			queue.push_back(std::move(action));
		}

		ready.notify_one();
	}


private:
	void Loop() {
		for (;;) {
			std::function<void()> action;
			{
				std::unique_lock<std::mutex> lock(mutex);
				ready.wait(lock, [this]() {
					return stopping || !queue.empty();
				});
				if (queue.empty()) {
					return;
				}

				action = std::move(queue.front());
				queue.pop_front();
			}

			action();
		}
	}


	std::mutex mutex;
	std::condition_variable ready;
	std::deque<std::function<void()>> queue;
	bool stopping = false;
	std::thread worker;
};


// A host stand-in for BleAdapter. It implements the virtuals and records what the helpers ask of it: the notifications with the value
// each one carried, and the advertising data. A test plays the peer with RemoteWrite(), which stores bytes in a characteristic the way
// the port does and then runs the characteristic's onWrite. The GATT table is the one the helpers add to with AddService().
//
// Two fakes joined by SetPeer() form a link: one plays the peripheral, with the table, and the other the central. The link's operations
// run in the host task, and their completions and events come from there. The knobs below inject the faults that the BLE loop check
// must catch; without them the fake behaves like a correct port.
class FakeBleAdapter : public BleAdapter {
public:
	struct Notification {
		const Characteristic *characteristic = nullptr;
		std::vector<uint8> value;
	};


	// A subscription of the other side to a characteristic of this side: notifications, or indications when indicate is set.
	struct Subscription {
		const Characteristic *characteristic = nullptr;
		bool indicate = false;
	};


	std::vector<Notification> notifications;
	std::size_t notifyCalls = 0;

	// The 1-based index of a Notify() call that the stack refuses with busy. 0 means no call is refused.
	std::size_t failNotifyCall = 0;

	// The MTU that GetMtu() reports for every connection.
	uint16 mtu = 23;

	std::vector<uint8> advertisingData;
	std::vector<uint8> scanResponseData;
	std::atomic<bool> advertising { false };
	int8 txPower = 0;

	// The other side of the link and the host task of the link. isCentral is set on the side that scans and connects.
	FakeBleAdapter *peer = nullptr;
	FakeHostTask *host = nullptr;
	bool isCentral = false;
	std::atomic<bool> linked { false };
	std::atomic<bool> encrypted { false };

	// Faults. Each one is injected on the side named in its comment.
	// On the peripheral: the Nth notification delivered to the central is lost.
	std::size_t dropNotificationAt = 0;
	// On the peripheral: the Nth notification is delivered twice.
	std::size_t repeatNotificationAt = 0;
	// On the peripheral: the Nth notification arrives after the N+1th.
	std::size_t swapNotificationAt = 0;
	// On the peripheral: each notification is delivered this many more times, so that more values arrive than the central stores.
	std::size_t duplicateNotifications = 0;
	// On the peripheral: a write longer than the storage is stored cut to the storage and acknowledged, instead of refused.
	bool acceptLongWrite = false;
	// On the central: the next Disconnected event of the link is not raised. The fault is used up by that one event.
	bool loseDisconnectedEvent = false;
	// On the central: a read returns at most this many bytes, as a read of one PDU does. 0 returns the whole value.
	uint16 readLimit = 0;
	// On the central: the next attempts to connect are refused: the stack ends each with ConnectFailed.
	std::size_t refuseAttempts = 0;
	// On the central: the next attempt to connect gets no event at all.
	std::size_t silentAttempts = 0;
	// On the peripheral: the link ends in the host task when the Nth notification is delivered, as a link lost in the middle does.
	std::size_t dropLinkAtNotification = 0;
	// On the central: a subscription to an encrypted characteristic pairs the link first, as a stack that pairs by itself does. The
	// SecurityChanged event comes before the subscription completes.
	bool pairOnSubscribe = false;
	// On the central: a subscription to an encrypted characteristic is accepted over an open link, which the port must refuse.
	bool ignoreEncryptionRule = false;


	// Stands in for the radio starting. Notify() and the helpers that check IsStarted() see the started state.
	void SetStarted(bool value) {
		started = value;
	}


	// Joins this fake and the other one into one link, with the host task that runs it.
	void SetPeer(FakeBleAdapter& other, FakeHostTask& hostTask) {
		peer = &other;
		other.peer = this;
		host = &hostTask;
		other.host = &hostTask;
	}


	// Raises an event the way a port does, so a test can check onEvent and the listener list.
	void Raise(Event event, ConnectionHandle connection) {
		RaiseEvent(event, connection);
	}


	// The service with the UUID, or nullptr when no service of the table has it.
	Service *FindService(const Uuid& uuid) {
		for (Service *service = services; service != nullptr; service = service->next) {
			if (service->uuid == uuid) {
				return service;
			}
		}

		return nullptr;
	}


	// The characteristic with the UUID in any service of the table, or nullptr.
	Characteristic *FindCharacteristic(const Uuid& uuid) {
		for (Service *service = services; service != nullptr; service = service->next) {
			for (Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (characteristic->uuid == uuid) {
					return characteristic;
				}
			}
		}

		return nullptr;
	}


	// The characteristic whose value has the handle, or nullptr. Handles are given by Initialization().
	Characteristic *FindByHandle(uint16 handle) {
		for (Service *service = services; service != nullptr; service = service->next) {
			for (Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (characteristic->valueHandle == handle) {
					return characteristic;
				}
			}
		}

		return nullptr;
	}


	// A remote write of a characteristic, as the port does it: a write longer than the storage is refused with outOfRange and nothing is
	// stored, unless acceptLongWrite is set. Otherwise the bytes are stored, the length is set, and onWrite runs.
	ResultStatus RemoteWrite(Characteristic& characteristic, std::span<const uint8> bytes, ConnectionHandle connection) {
		// A constant value has no storage, and a port refuses a write to it before the value is touched.
		if (characteristic.GetStorage() == nullptr) {
			return ResultStatus::notSupported;
		}

		if (bytes.size() > characteristic.GetCapacity() && !acceptLongWrite) {
			return ResultStatus::outOfRange;
		}

		std::size_t stored = std::min<std::size_t>(bytes.size(), characteristic.GetCapacity());
		if (stored > 0) {
			std::memcpy(characteristic.GetStorage(), bytes.data(), stored);
		}

		characteristic.SetLength(static_cast<uint16>(stored));
		if (characteristic.onWrite != nullptr) {
			characteristic.onWrite(connection);
		}

		return ResultStatus::ok;
	}


	ResultStatus Stop() override {
		started = false;
		return ResultStatus::ok;
	}


	// The advertising data and the scan response are built from the configuration when they are not raw: the service UUID, and the name.
	ResultStatus StartAdvertising(const AdvertisingConfig& config) override {
		advertisingData.assign(config.advertisingData.begin(), config.advertisingData.end());
		scanResponseData.assign(config.scanResponseData.begin(), config.scanResponseData.end());

		// The reports are built by the library's builder, so they carry the Bluetooth byte order of the fields.
		uint8 advertisementStorage[BleAdapter::maxLegacyDataSize] = {};
		AdvertisingDataBuilder advertisement(advertisementStorage);
		advertisement.AddFlags(AdvertisingDataBuilder::flagGeneralDiscoverable | AdvertisingDataBuilder::flagBrEdrNotSupported);
		if (config.serviceUuidCount > 0 && config.serviceUuids != nullptr) {
			advertisement.AddUuids128(std::span<const BleAdapter::Uuid>(config.serviceUuids, config.serviceUuidCount));
		}

		uint8 responseStorage[BleAdapter::maxLegacyDataSize] = {};
		AdvertisingDataBuilder response(responseStorage);
		const char *name = GetParameters().deviceName;
		if (config.includeName && name != nullptr) {
			response.AddCompleteName(name);
		}

		advertisingReport.assign(advertisement.Data().begin(), advertisement.Data().end());
		scanReport.assign(response.Data().begin(), response.Data().end());
		advertising = true;
		if (peer != nullptr && host != nullptr && peer->scanning.load()) {
			peer->Report(advertisingReport, scanReport);
		}

		return ResultStatus::ok;
	}


	ResultStatus StopAdvertising() override {
		advertising = false;
		return ResultStatus::ok;
	}


	// Copies the value at the time of the call, as the port does: a later SetValue() does not change the notification. With a peer, the
	// notification is delivered in the host task to each subscribed central.
	ResultStatus Notify(Characteristic& characteristic) override {
		if (!started) {
			return ResultStatus::noInit;
		}

		notifyCalls++;
		if (notifyCalls == failNotifyCall) {
			return ResultStatus::busy;
		}

		Notification notification;
		notification.characteristic = &characteristic;
		notification.value.assign(characteristic.GetValue(), characteristic.GetValue() + characteristic.GetLength());
		notifications.push_back(notification);
		if (peer != nullptr && host != nullptr) {
			const Characteristic *source = &characteristic;
			std::vector<uint8> value = notification.value;
			host->Post([this, source, value]() {
				DeliverNotification(*source, value);
			});
		}

		return ResultStatus::ok;
	}


	ResultStatus Disconnect(ConnectionHandle /*connection*/) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::ok;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		host->Post([this]() {
			EndLink();
		});
		return ResultStatus::ok;
	}


	Result<int8> GetRssi(ConnectionHandle /*connection*/) override {
		return static_cast<int8>(-40);
	}


	// Every connection has the same MTU, which a test sets.
	Result<uint16> GetMtu(ConnectionHandle /*connection*/) override {
		return mtu;
	}


	Result<Address> GetAddress() override {
		return Address{};
	}


	Result<Address> GetPeerAddress(ConnectionHandle /*connection*/) override {
		return Address{};
	}


	// Scans until StopScan(). The peer's advertising is reported when it advertises, and again each time it starts to advertise during the
	// scan, as a radio reports each advertisement. A report is the advertisement, then the scan response, both from one address.
	ResultStatus StartScan(const ScanConfig& /*config*/, Callback::Function<void(const ScanResult& result)> onResult) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::ok;
		}

		scanCallback = onResult;
		scanning = true;
		if (peer->advertising.load()) {
			Report(peer->advertisingReport, peer->scanReport);
		}

		return ResultStatus::ok;
	}


	ResultStatus StopScan() override {
		scanning = false;
		return ResultStatus::ok;
	}


	ResultStatus SetTxPower(int8 dBm) override {
		txPower = dBm;
		return ResultStatus::ok;
	}


	// Central side. The link comes up in the host task: both sides raise Connected. A peer that does not advertise refuses the attempt.
	ResultStatus Connect(const Address& /*address*/, const ConnectConfig& config) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (config.timeoutMs == 0U || config.timeoutMs > maxConnectTimeoutMs) {
			return ResultStatus::invalidParameter;
		}

		if (silentAttempts > 0U) {
			silentAttempts--;
			return ResultStatus::ok;
		}

		bool refused = refuseAttempts > 0U;
		if (refused) {
			refuseAttempts--;
		}

		host->Post([this, refused]() {
			if (refused || !peer->advertising.load()) {
				RaiseEvent(Event::ConnectFailed, invalidConnection);
				return;
			}

			linked = true;
			peer->linked = true;
			encrypted = false;
			peer->encrypted = false;
			peer->advertising = false;
			peer->Raise(Event::Connected, connectionHandle);
			Raise(Event::Connected, connectionHandle);
		});
		return ResultStatus::ok;
	}


	ResultStatus CancelConnect() override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
	}


	// Discovery fills the spans in the caller's order and completes in the host task. The table of the peer is the one it was given.
	ResultStatus DiscoverService(ConnectionHandle /*connection*/, const Uuid& uuid, std::span<RemoteService> services, CountCallback onComplete) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		uint16 found = 0U;
		for (Service *service = peer->services; service != nullptr; service = service->next) {
			if (service->uuid != uuid) {
				continue;
			}

			if (found < services.size()) {
				services[found].uuid = service->uuid;
				services[found].startHandle = 1U;
				services[found].endHandle = 0xFFFFU;
			}

			found++;
		}

		return CompleteCount(found, services.size(), onComplete);
	}


	ResultStatus DiscoverCharacteristics(ConnectionHandle /*connection*/, const RemoteService& service, std::span<RemoteCharacteristic> characteristics,
		CountCallback onComplete) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		Service *found = peer->FindService(service.uuid);
		uint16 count = 0U;
		if (found != nullptr) {
			for (Characteristic *characteristic = found->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				if (count < characteristics.size()) {
					RemoteCharacteristic& remote = characteristics[count];
					remote.uuid = characteristic->uuid;
					remote.properties = characteristic->properties;
					remote.declarationHandle = static_cast<uint16>(characteristic->valueHandle - 1U);
					remote.valueHandle = characteristic->valueHandle;
					remote.endHandle = characteristic->next != nullptr ? static_cast<uint16>(characteristic->next->valueHandle - 2U)
						: static_cast<uint16>(characteristic->valueHandle + 3U);
					remote.clientConfigurationHandle = 0U;
				}

				count++;
			}
		}

		return CompleteCount(count, characteristics.size(), onComplete);
	}


	// The descriptors after the value: the user description of the characteristic, then the Client Characteristic Configuration that the stack
	// adds for notify and indicate. The configuration's handle is set on the remote characteristic.
	ResultStatus DiscoverDescriptors(ConnectionHandle /*connection*/, RemoteCharacteristic& characteristic, std::span<RemoteDescriptor> descriptors,
		CountCallback onComplete) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		Characteristic *target = peer->FindByHandle(characteristic.valueHandle);
		if (target == nullptr) {
			return ResultStatus::notExist;
		}

		uint16 count = 0U;
		uint16 handle = static_cast<uint16>(characteristic.valueHandle + 1U);
		for (Descriptor *descriptor = target->descriptors; descriptor != nullptr; descriptor = descriptor->next) {
			if (count < descriptors.size()) {
				descriptors[count].uuid = descriptor->uuid;
				descriptors[count].handle = handle;
			}

			count++;
			handle++;
		}

		characteristic.clientConfigurationHandle = 0U;
		if (target->properties.notify || target->properties.indicate) {
			characteristic.clientConfigurationHandle = handle;
			if (count < descriptors.size()) {
				descriptors[count].uuid = clientCharacteristicConfigurationUuid;
				descriptors[count].handle = handle;
			}

			count++;
		}

		return CompleteCount(count, descriptors.size(), onComplete);
	}


	// The read runs the characteristic's onRead, then copies the value. A value longer than the buffer completes with bufferOverflow.
	ResultStatus ReadCharacteristic(ConnectionHandle /*connection*/, const RemoteCharacteristic& characteristic, std::span<uint8> buffer,
		CountCallback onComplete) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		Characteristic *target = peer->FindByHandle(characteristic.valueHandle);
		if (target == nullptr) {
			return ResultStatus::notExist;
		}

		if (!target->properties.read) {
			return ResultStatus::notSupported;
		}

		uint16 limit = readLimit;
		host->Post([target, buffer, onComplete, limit]() {
			if (target->onRead != nullptr) {
				target->onRead(connectionHandle);
			}

			std::size_t length = target->GetLength();
			std::size_t served = (limit != 0U && limit < length) ? limit : length;
			std::size_t count = std::min(served, buffer.size());
			if (count > 0U) {
				std::memcpy(buffer.data(), target->GetValue(), count);
			}

			ResultStatus status = served > buffer.size() ? ResultStatus::bufferOverflow : ResultStatus::ok;
			onComplete(status, static_cast<uint16>(count));
		});
		return ResultStatus::ok;
	}


	// The write runs in the host task. A write the peer refuses completes with error, as the stack reports a refused ATT write.
	ResultStatus WriteCharacteristic(ConnectionHandle /*connection*/, const RemoteCharacteristic& characteristic, std::span<const uint8> value,
		CompletionCallback onComplete) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		Characteristic *target = peer->FindByHandle(characteristic.valueHandle);
		if (target == nullptr) {
			return ResultStatus::notExist;
		}

		if (!target->properties.write) {
			return ResultStatus::notSupported;
		}

		std::vector<uint8> copy(value.begin(), value.end());
		FakeBleAdapter *remote = peer;
		host->Post([remote, target, copy, onComplete]() {
			ResultStatus status = remote->RemoteWrite(*target, copy, connectionHandle);
			onComplete(status == ResultStatus::ok ? ResultStatus::ok : ResultStatus::error);
		});
		return ResultStatus::ok;
	}


	// A write without response has no completion. It is queued in order in the host task.
	ResultStatus WriteCharacteristicWithoutResponse(ConnectionHandle /*connection*/, const RemoteCharacteristic& characteristic,
		std::span<const uint8> value) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		Characteristic *target = peer->FindByHandle(characteristic.valueHandle);
		if (target == nullptr) {
			return ResultStatus::notExist;
		}

		if (!target->properties.writeWithoutResponse) {
			return ResultStatus::notSupported;
		}

		std::vector<uint8> copy(value.begin(), value.end());
		FakeBleAdapter *remote = peer;
		host->Post([remote, target, copy]() {
			remote->RemoteWrite(*target, copy, connectionHandle);
		});
		return ResultStatus::ok;
	}


	ResultStatus Subscribe(ConnectionHandle /*connection*/, RemoteCharacteristic& characteristic, bool indicate, CompletionCallback onComplete) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		if (characteristic.clientConfigurationHandle == 0U) {
			return ResultStatus::notExist;
		}

		if (indicate ? !characteristic.properties.indicate : !characteristic.properties.notify) {
			return ResultStatus::notSupported;
		}

		Characteristic *target = peer->FindByHandle(characteristic.valueHandle);
		if (target == nullptr) {
			return ResultStatus::notExist;
		}

		RemoteCharacteristic *remote = &characteristic;
		FakeBleAdapter *other = peer;
		bool protectedTarget = target->readSecurity != BleAdapter::Security::Open;
		host->Post([this, other, target, remote, indicate, onComplete, protectedTarget]() {
			// The rule of the port: a subscription to an encrypted characteristic needs an encrypted link.
			if (protectedTarget && !encrypted.load() && !ignoreEncryptionRule) {
				if (!pairOnSubscribe) {
					onComplete(ResultStatus::error);
					return;
				}

				encrypted = true;
				other->encrypted = true;
				other->Raise(Event::SecurityChanged, connectionHandle);
				Raise(Event::SecurityChanged, connectionHandle);
			}

			other->subscriptions.push_back(Subscription{ target, indicate });
			remoteSubscriptions.push_back(remote);
			if (target->onSubscribe) {
				target->onSubscribe(connectionHandle, !indicate, indicate);
			}

			onComplete(ResultStatus::ok);
		});
		return ResultStatus::ok;
	}


	ResultStatus Unsubscribe(ConnectionHandle /*connection*/, RemoteCharacteristic& characteristic, CompletionCallback onComplete) override {
		if (peer == nullptr || host == nullptr) {
			return ResultStatus::notSupported;
		}

		if (!linked.load()) {
			return ResultStatus::noConnection;
		}

		if (characteristic.clientConfigurationHandle == 0U) {
			return ResultStatus::notExist;
		}

		Characteristic *target = peer->FindByHandle(characteristic.valueHandle);
		if (target == nullptr) {
			return ResultStatus::notExist;
		}

		RemoteCharacteristic *remote = &characteristic;
		FakeBleAdapter *other = peer;
		host->Post([this, other, target, remote, onComplete]() {
			other->subscriptions.erase(std::remove_if(other->subscriptions.begin(), other->subscriptions.end(),
				[target](const Subscription& subscription) {
					return subscription.characteristic == target;
				}), other->subscriptions.end());
			remoteSubscriptions.erase(std::remove(remoteSubscriptions.begin(), remoteSubscriptions.end(), remote), remoteSubscriptions.end());
			if (target->onSubscribe) {
				target->onSubscribe(connectionHandle, false, false);
			}

			onComplete(ResultStatus::ok);
		});
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		started = true;

		// The handles: each characteristic has a declaration, a value, and up to two descriptors, so four handles in all.
		uint16 handle = 2U;
		for (Service *service = services; service != nullptr; service = service->next) {
			for (Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
				characteristic->valueHandle = static_cast<uint16>(handle + 1U);
				handle = static_cast<uint16>(handle + 4U);
			}
		}

		return ResultStatus::ok;
	}


private:
	static constexpr ConnectionHandle connectionHandle = 1U;

	std::vector<uint8> advertisingReport;
	std::vector<uint8> scanReport;
	Callback::Function<void(const ScanResult& result)> scanCallback;
	std::atomic<bool> scanning { false };
	std::vector<RemoteCharacteristic *> remoteSubscriptions;
	std::vector<Subscription> subscriptions;
	std::size_t deliveredNotifications = 0U;
	std::vector<uint8> heldNotification;
	bool holdingNotification = false;


	// Posts the reports of one advertisement to the host task. They reach the scan callback when the scan is still running then.
	void Report(std::vector<uint8> advertisement, std::vector<uint8> response) {
		host->Post([this, advertisement, response]() {
			if (!scanning.load() || !scanCallback) {
				return;
			}

			ScanResult result;
			result.rssi = -40;
			result.connectable = true;
			result.data = advertisement.data();
			result.dataSize = static_cast<uint8>(advertisement.size());
			scanCallback(result);

			result.scanResponse = true;
			result.data = response.data();
			result.dataSize = static_cast<uint8>(response.size());
			scanCallback(result);
		});
	}


	// Completes a discovery in the host task. found entries were there; the span took what fit, and bufferOverflow tells that it did not all fit.
	ResultStatus CompleteCount(uint16 found, std::size_t spanSize, CountCallback onComplete) {
		uint16 stored = static_cast<uint16>(std::min<std::size_t>(found, spanSize));
		ResultStatus status = found > spanSize ? ResultStatus::bufferOverflow : ResultStatus::ok;
		host->Post([onComplete, status, stored]() {
			onComplete(status, stored);
		});
		return ResultStatus::ok;
	}


	// Runs in the host task of the peripheral side. The Nth notification is the one the loss, the repetition and the swap count.
	void DeliverNotification(const Characteristic& source, const std::vector<uint8>& value) {
		for (const Subscription& subscription : subscriptions) {
			if (subscription.characteristic != &source) {
				continue;
			}

			if (subscription.indicate) {
				DeliverTo(source, value, true);
				continue;
			}

			deliveredNotifications++;
			if (deliveredNotifications == dropLinkAtNotification) {
				host->Post([this]() {
					EndLink();
				});
				return;
			}

			if (deliveredNotifications == dropNotificationAt) {
				continue;
			}

			if (deliveredNotifications == swapNotificationAt) {
				heldNotification = value;
				holdingNotification = true;
				continue;
			}

			DeliverTo(source, value, false);
			if (deliveredNotifications == repeatNotificationAt) {
				DeliverTo(source, value, false);
			}

			for (std::size_t copy = 0U; copy < duplicateNotifications; copy++) {
				DeliverTo(source, value, false);
			}

			if (holdingNotification) {
				holdingNotification = false;
				DeliverTo(source, heldNotification, false);
			}
		}
	}


	// Calls the callback of the subscribed remote characteristic of the central. A notification that is not subscribed reaches nobody.
	void DeliverTo(const Characteristic& source, const std::vector<uint8>& value, bool indicate) {
		for (RemoteCharacteristic *remote : peer->remoteSubscriptions) {
			if (remote->valueHandle != source.valueHandle || !remote->onNotify) {
				continue;
			}

			remote->onNotify(connectionHandle, std::span<const uint8>(value.data(), value.size()), indicate);
		}
	}


	// Ends the link on both sides, in the host task. The central may lose its event, as the fault of loseDisconnectedEvent says.
	void EndLink() {
		if (!linked.exchange(false)) {
			return;
		}

		FakeBleAdapter *central = isCentral ? this : peer;
		FakeBleAdapter *peripheral = isCentral ? peer : this;
		peer->linked = false;
		subscriptions.clear();
		remoteSubscriptions.clear();
		peer->subscriptions.clear();
		peer->remoteSubscriptions.clear();
		encrypted = false;
		peer->encrypted = false;
		peripheral->Raise(Event::Disconnected, connectionHandle);
		if (central->loseDisconnectedEvent) {
			central->loseDisconnectedEvent = false;
		} else {
			central->Raise(Event::Disconnected, connectionHandle);
		}
	}


};


// True when the two byte sequences have the same length and the same bytes.
inline bool SameBytes(std::span<const uint8> actual, std::span<const uint8> expected) {
	return actual.size() == expected.size() && std::equal(actual.begin(), actual.end(), expected.begin());
}


// The bytes of a characteristic's value, as a span.
inline std::span<const uint8> ValueOf(const BleAdapter::AttributeValue& value) {
	return std::span<const uint8>(value.GetValue(), value.GetLength());
}
