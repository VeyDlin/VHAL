#pragma once
#include <VHAL.h>
#include <Adapter/BLEAdapter.h>
#include <Utilities/Callback/Function.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>


// A host stand-in for BLEAdapter. It implements the virtuals and records what the helpers ask of it: the notifications with the value
// each one carried, and the advertising data. A test plays the peer with RemoteWrite(), which stores bytes in a characteristic the way
// the port does and then runs the characteristic's onWrite. The GATT table is the one the helpers add to with AddService().
class FakeBLEAdapter : public BLEAdapter {
public:
	struct Notification {
		const Characteristic *characteristic = nullptr;
		std::vector<uint8> value;
	};


	std::vector<Notification> notifications;
	std::size_t notifyCalls = 0;

	// The 1-based index of a Notify() call that the stack refuses with busy. 0 means no call is refused.
	std::size_t failNotifyCall = 0;

	// The MTU that GetMtu() reports for every connection.
	uint16 mtu = 23;

	std::vector<uint8> advertisingData;
	std::vector<uint8> scanResponseData;
	bool advertising = false;
	int8 txPower = 0;


	// Stands in for the radio starting. Notify() and the helpers that check IsStarted() see the started state.
	void SetStarted(bool value) {
		started = value;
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


	// A remote write of a characteristic, as the port does it: a write longer than the storage is refused with outOfRange and nothing is
	// stored. Otherwise the bytes are stored, the length is set, and onWrite runs.
	ResultStatus RemoteWrite(Characteristic& characteristic, std::span<const uint8> bytes, ConnectionHandle connection) {
		// A constant value has no storage, and a port refuses a write to it before the value is touched.
		if (characteristic.GetStorage() == nullptr) {
			return ResultStatus::notSupported;
		}

		if (bytes.size() > characteristic.GetCapacity()) {
			return ResultStatus::outOfRange;
		}

		if (!bytes.empty()) {
			std::memcpy(characteristic.GetStorage(), bytes.data(), bytes.size());
		}

		characteristic.SetLength(static_cast<uint16>(bytes.size()));
		if (characteristic.onWrite != nullptr) {
			characteristic.onWrite(connection);
		}

		return ResultStatus::ok;
	}


	ResultStatus Stop() override {
		started = false;
		return ResultStatus::ok;
	}


	ResultStatus StartAdvertising(const AdvertisingConfig& config) override {
		advertisingData.assign(config.advertisingData.begin(), config.advertisingData.end());
		scanResponseData.assign(config.scanResponseData.begin(), config.scanResponseData.end());
		advertising = true;
		return ResultStatus::ok;
	}


	ResultStatus StopAdvertising() override {
		advertising = false;
		return ResultStatus::ok;
	}


	// Copies the value at the time of the call, as the port does: a later SetValue() does not change the notification.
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
		return ResultStatus::ok;
	}


	ResultStatus Disconnect(ConnectionHandle /*connection*/) override {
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


	ResultStatus StartScan(const ScanConfig& /*config*/, Callback::Function<void(const ScanResult& result)> /*onResult*/) override {
		return ResultStatus::ok;
	}


	ResultStatus StopScan() override {
		return ResultStatus::ok;
	}


	ResultStatus SetTxPower(int8 dBm) override {
		txPower = dBm;
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


// True when the two byte sequences have the same length and the same bytes.
inline bool SameBytes(std::span<const uint8> actual, std::span<const uint8> expected) {
	return actual.size() == expected.size() && std::equal(actual.begin(), actual.end(), expected.begin());
}


// The bytes of a characteristic's value, as a span.
inline std::span<const uint8> ValueOf(const BLEAdapter::AttributeValue& value) {
	return std::span<const uint8>(value.GetValue(), value.GetLength());
}
