#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/HID/HidAdvertising.h>
#include <Protocols/BLE/HID/HidReportMap.h>
#include <array>
#include <type_traits>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// A report that the service does not have. It takes the constructor arguments of a report and holds nothing, so a device that is not chosen
// costs no storage.
struct HidNothing {
	explicit HidNothing(BLEAdapter::Properties /*properties*/) { }
};


// The HID over GATT service (0x1812) with the keyboard, the mouse and the consumer control, in any combination. The template arguments
// choose the reports: a device that is not chosen has no report in the map, no storage and no characteristic.
//
// The table is HID Information (0x2A4A, constant), Report Map (0x2A4B, constant in flash), HID Control Point (0x2A4C, write without
// response) and then, for each chosen report, a Report (0x2A4D) with its Report Reference (0x2908). Every characteristic and descriptor
// is Encrypted, so the application turns bonding on in BLEAdapter::Parameters.
//
// The service does not use onEvent: subscriptions come from each report's Characteristic::onSubscribe. It has no Protocol Mode and no
// boot reports: the references give boot items only for a boot keyboard and mouse, and the old nRF8001 driver, which runs the report
// protocol alone, has neither (see the wiki).
//
// Register() adds the service before the radio starts. The object must not move, and it lives as long as the radio.
template<bool WithKeyboard, bool WithMouse, bool WithConsumerControl>
class HidService {
	static_assert(WithKeyboard || WithMouse || WithConsumerControl, "BLE HID: a service needs at least one device");


public:
	static constexpr uint16 serviceUuid = HidAdvertising::serviceUuid;
	static constexpr uint16 hidInformationUuid = 0x2A4A;
	static constexpr uint16 reportMapUuid = 0x2A4B;
	static constexpr uint16 controlPointUuid = 0x2A4C;

	// HID Information: the bcdHID 0x0111 (HID 1.11, little-endian), the country code 0 and the flags, RemoteWake (bit 0) and
	// NormallyConnectable (bit 1). The values are ESP-IDF's hidInfo in ble_hidd.c and the nRF8001 driver's hidInformationCharacteriticValue.
	static constexpr uint8 flagRemoteWake = 0x01;
	static constexpr uint8 flagNormallyConnectable = 0x02;


private:
	using ReportMapDescriptor = HidReportMap<WithKeyboard, WithMouse, WithConsumerControl>::Descriptor;

	static constexpr std::array<uint8, 4> hidInformationValue = { 0x11, 0x01, 0x00, flagRemoteWake | flagNormallyConnectable };

	BLEAdapter::Service service;
	BLEAdapter::Characteristic hidInformation;
	BLEAdapter::Characteristic reportMap;
	BLEAdapter::CharacteristicStatic<1> controlPoint;
	[[no_unique_address]] std::conditional_t<WithKeyboard, HidKeyboardInputReport, HidNothing> keyboardInput;
	[[no_unique_address]] std::conditional_t<WithKeyboard, HidKeyboardOutputReport, HidNothing> keyboardOutput;
	[[no_unique_address]] std::conditional_t<WithMouse, HidMouseInputReport, HidNothing> mouseInput;
	[[no_unique_address]] std::conditional_t<WithConsumerControl, HidConsumerControlInputReport, HidNothing> consumerControlInput;


public:
	HidService()
		: service(BLEAdapter::Uuid(serviceUuid)),
		hidInformation(
			BLEAdapter::Uuid(hidInformationUuid),
			BLEAdapter::Properties{ .read = true },
			hidInformationValue.data(),
			static_cast<uint16>(hidInformationValue.size())
		),
		reportMap(
			BLEAdapter::Uuid(reportMapUuid),
			BLEAdapter::Properties{ .read = true },
			ReportMapDescriptor::Bytes.data(),
			static_cast<uint16>(ReportMapDescriptor::Bytes.size())
		),
		controlPoint(BLEAdapter::Uuid(controlPointUuid), BLEAdapter::Properties{ .writeWithoutResponse = true }),
		keyboardInput(BLEAdapter::Properties{ .read = true, .notify = true }),
		keyboardOutput(BLEAdapter::Properties{ .read = true, .write = true, .writeWithoutResponse = true }),
		mouseInput(BLEAdapter::Properties{ .read = true, .notify = true }),
		consumerControlInput(BLEAdapter::Properties{ .read = true, .notify = true }) {
		hidInformation.readSecurity = BLEAdapter::Security::Encrypted;
		hidInformation.writeSecurity = BLEAdapter::Security::Encrypted;
		reportMap.readSecurity = BLEAdapter::Security::Encrypted;
		reportMap.writeSecurity = BLEAdapter::Security::Encrypted;
		controlPoint.readSecurity = BLEAdapter::Security::Encrypted;
		controlPoint.writeSecurity = BLEAdapter::Security::Encrypted;

		service.AddCharacteristic(hidInformation);
		service.AddCharacteristic(reportMap);
		service.AddCharacteristic(controlPoint);
		if constexpr (WithKeyboard) {
			service.AddCharacteristic(keyboardInput.GetCharacteristic());
			service.AddCharacteristic(keyboardOutput.GetCharacteristic());
		}

		if constexpr (WithMouse) {
			service.AddCharacteristic(mouseInput.GetCharacteristic());
		}

		if constexpr (WithConsumerControl) {
			service.AddCharacteristic(consumerControlInput.GetCharacteristic());
		}
	}


	HidService(const HidService&) = delete;
	HidService& operator=(const HidService&) = delete;


	// Adds the service to the table. A started radio returns busy.
	ResultStatus Register(BLEAdapter& ble) {
		return ble.AddService(service);
	}


	// The reports of the chosen devices. A call for a device that is not chosen does not compile.
	HidKeyboardInputReport& KeyboardInput() {
		static_assert(WithKeyboard, "BLE HID: the service has no keyboard");
		return keyboardInput;
	}


	HidKeyboardOutputReport& KeyboardOutput() {
		static_assert(WithKeyboard, "BLE HID: the service has no keyboard");
		return keyboardOutput;
	}


	HidMouseInputReport& MouseInput() {
		static_assert(WithMouse, "BLE HID: the service has no mouse");
		return mouseInput;
	}


	HidConsumerControlInputReport& ConsumerControlInput() {
		static_assert(WithConsumerControl, "BLE HID: the service has no consumer control");
		return consumerControlInput;
	}
};
