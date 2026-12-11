#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/VUB/Link/BleLink.h>
#include <Utilities/Result/ResultStatus.h>
#include <atomic>
#include <cstddef>


// The bootloader's BLE link on VUB. It registers the GATT of the bootloader service (the same UUIDs as BLECommunication: service 4242, RX
// 4243 written with and without response, TX 4244 notified), owns a BleLink over those two characteristics, and advertises the service.
// The stack of the bootloader is built over Link(). The class does not run the stack: the application calls the stack's Process() and this
// class's Process() from its loop.
//
// The bytes on the link are the COBS frames of the bootloader's chain, in chunks of 20 bytes. Reliable does the delivery, so the class
// carries no framing of its own.
//
// Setup order: RegisterService() -> ble.SetParameters() -> StartAdvertising() -> Process() and the stack's Process() regularly.
// RegisterService() must run before SetParameters(), because the GATT table is fixed once the radio starts.
//
// A disconnect ends the peer's session in the link, and the stack's peer restart closes the open upload of the peer that fell. The class
// has no reset signal of its own. The old class's reset signals map as follows: a connect and a disconnect reach the stack through the
// link's connection-is-peer trait; a failed outgoing message and a receive reset are the Reliable layer's and Requests' business.
//
// Advertising is restarted by Process() after each disconnect. The adapter's ports differ: the nRF8001 stops advertising at a disconnect,
// and the ESP32 port does not restart it either, so the class restarts it on every port, as BLECommunication does.
//
// Threading: the link's callbacks and the disconnect listener run in the BLE host task. Process() and StartAdvertising() run in the
// application's task.
template<std::size_t RxBufferBytes = 128, std::size_t MaxPacketBytes = 128>
class BLEVubCommunication {
public:
	using LinkType = VUB::BleLink<RxBufferBytes, MaxPacketBytes>;


private:
	static constexpr std::size_t chunkBytes = 20;
	static constexpr const char *serviceUuidText = "00004242-0000-1000-8000-00805F9B34FB";
	static constexpr const char *rxUuidText = "00004243-0000-1000-8000-00805F9B34FB";
	static constexpr const char *txUuidText = "00004244-0000-1000-8000-00805F9B34FB";

	BLEAdapter& ble;

	// The adapter keeps pointers to these objects, so they must not move and must outlive the radio.
	BLEAdapter::Uuid serviceUuid = BLEAdapter::Uuid::FromString(serviceUuidText);
	BLEAdapter::Service service;
	BLEAdapter::CharacteristicStatic<chunkBytes> rxCharacteristic;
	BLEAdapter::CharacteristicStatic<chunkBytes> txCharacteristic;
	LinkType link;
	BLEAdapter::EventListener disconnectListener;

	// Set in the host task by a disconnect, and cleared by Process() once the advertising is restarted.
	std::atomic<bool> restartAdvertising = false;

	// Application task only.
	bool advertising = false;
	BLEAdapter::AdvertisingConfig advertisingConfig;


public:
	BLEVubCommunication(BLEAdapter& bleAdapter) :
		ble(bleAdapter),
		service(serviceUuid),
		rxCharacteristic(BLEAdapter::Uuid::FromString(rxUuidText), { .write = true, .writeWithoutResponse = true }),
		txCharacteristic(BLEAdapter::Uuid::FromString(txUuidText), { .notify = true }),
		link(ble, rxCharacteristic, txCharacteristic) {
		service.AddCharacteristic(rxCharacteristic);
		service.AddCharacteristic(txCharacteristic);

		disconnectListener.onEvent = [this](BLEAdapter::Event event, BLEAdapter::ConnectionHandle connection) {
			OnBleEvent(event, connection);
		};

		ble.AddEventListener(disconnectListener);
	}


	// The adapter and the link keep pointers to the callbacks of this object, so they are cleared with it.
	~BLEVubCommunication() {
		ble.RemoveEventListener(disconnectListener);
	}


	BLEVubCommunication(const BLEVubCommunication&) = delete;


	BLEVubCommunication& operator=(const BLEVubCommunication&) = delete;


	// Adds the service to the adapter's GATT table. Call it before ble.SetParameters() starts the radio.
	// Returns busy when the radio is already started. Adding the service again does nothing.
	ResultStatus RegisterService() {
		return ble.AddService(service);
	}


	// Advertises the bootloader service UUID unless the caller gives service UUIDs. The config's manufacturer data must outlive advertising.
	ResultStatus StartAdvertising(const BLEAdapter::AdvertisingConfig& config) {
		advertisingConfig = config;
		if (advertisingConfig.serviceUuidCount == 0) {
			advertisingConfig.serviceUuids = &serviceUuid;
			advertisingConfig.serviceUuidCount = 1;
		}

		restartAdvertising = false;
		ResultStatus status = ble.StartAdvertising(advertisingConfig);
		advertising = status == ResultStatus::ok;
		return status;
	}


	ResultStatus StopAdvertising() {
		advertising = false;
		restartAdvertising = false;
		return ble.StopAdvertising();
	}


	// The link the stack of the bootloader runs over.
	LinkType& Link() {
		return link;
	}


	// Restarts the advertising after a disconnect, when it was started and is not running. A restart the adapter refuses is tried again.
	void Process() {
		if (restartAdvertising && advertising) {
			if (ble.StartAdvertising(advertisingConfig) == ResultStatus::ok) {
				restartAdvertising = false;
			}
		}
	}


private:
	// Host task. A disconnect asks for the advertising to restart. A connect needs nothing: the link takes the peer itself.
	void OnBleEvent(BLEAdapter::Event event, BLEAdapter::ConnectionHandle connection) {
		static_cast<void>(connection);
		if (event == BLEAdapter::Event::Disconnected) {
			restartAdvertising = true;
		}
	}
};
