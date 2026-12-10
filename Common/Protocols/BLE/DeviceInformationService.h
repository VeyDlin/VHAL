#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/ConstantTextCharacteristic.h>
#include <array>


// The Device Information Service (0x180A). Each of the six strings is optional: a string that is nullptr has no characteristic in the
// table, so a peer does not see it. Every characteristic is a constant, read-only text in flash. The texts must outlive the service.
//
// The PnP ID (0x2A50) is optional too. It is given as a PnpId that the application keeps in flash, and when it is nullptr the service has
// no PnP ID characteristic in the table. A HID over GATT device passes one, since the HID profile needs it.
//
// The service is registered with Register() before the radio starts. Its table holds pointers into this object, so the object must
// not move, and it lives as long as the radio.
class DeviceInformationService {
public:
	static constexpr uint16 serviceUuid = 0x180A;
	static constexpr uint16 pnpIdUuid = 0x2A50;
	static constexpr uint16 manufacturerNameUuid = 0x2A29;
	static constexpr uint16 modelNumberUuid = 0x2A24;
	static constexpr uint16 serialNumberUuid = 0x2A25;
	static constexpr uint16 hardwareRevisionUuid = 0x2A27;
	static constexpr uint16 firmwareRevisionUuid = 0x2A26;
	static constexpr uint16 softwareRevisionUuid = 0x2A28;


	struct Strings {
		const char *manufacturerName = nullptr;
		const char *modelNumber = nullptr;
		const char *serialNumber = nullptr;
		const char *hardwareRevision = nullptr;
		const char *firmwareRevision = nullptr;
		const char *softwareRevision = nullptr;
	};


	// The 7 bytes of the PnP ID: the vendor ID source, then the vendor ID, the product ID and the version, each little-endian. The layout is the
	// pnp_val of ESP-IDF's ble_hidd.c, whose comment gives the source as 0x1 for Bluetooth and 0x2 for USB (ESP writes 0x2).
	struct PnpId {
		std::array<uint8, 7> bytes = {};


		static constexpr PnpId Make(uint8 vendorIdSource, uint16 vendorId, uint16 productId, uint16 version) {
			PnpId value;
			value.bytes = {
				vendorIdSource,
				static_cast<uint8>(vendorId & 0xFF),
				static_cast<uint8>(vendorId >> 8),
				static_cast<uint8>(productId & 0xFF),
				static_cast<uint8>(productId >> 8),
				static_cast<uint8>(version & 0xFF),
				static_cast<uint8>(version >> 8)
			};
			return value;
		}
	};


private:
	BLEAdapter::Service service;
	BLEAdapter::Characteristic pnpIdCharacteristic;
	ConstantTextCharacteristic manufacturerName;
	ConstantTextCharacteristic modelNumber;
	ConstantTextCharacteristic serialNumber;
	ConstantTextCharacteristic hardwareRevision;
	ConstantTextCharacteristic firmwareRevision;
	ConstantTextCharacteristic softwareRevision;


public:
	explicit DeviceInformationService(const Strings& strings, const PnpId *pnpId = nullptr)
		: service(BLEAdapter::Uuid(serviceUuid)),
		pnpIdCharacteristic(
			BLEAdapter::Uuid(pnpIdUuid),
			BLEAdapter::Properties{ .read = true },
			pnpId != nullptr ? pnpId->bytes.data() : nullptr,
			static_cast<uint16>(pnpId != nullptr ? pnpId->bytes.size() : 0)
		),
		manufacturerName(BLEAdapter::Uuid(manufacturerNameUuid), strings.manufacturerName),
		modelNumber(BLEAdapter::Uuid(modelNumberUuid), strings.modelNumber),
		serialNumber(BLEAdapter::Uuid(serialNumberUuid), strings.serialNumber),
		hardwareRevision(BLEAdapter::Uuid(hardwareRevisionUuid), strings.hardwareRevision),
		firmwareRevision(BLEAdapter::Uuid(firmwareRevisionUuid), strings.firmwareRevision),
		softwareRevision(BLEAdapter::Uuid(softwareRevisionUuid), strings.softwareRevision) {
		// The PnP ID comes first, as ESP-IDF adds it (ble_hidd.c), so a host that reads the table in order meets it before the strings.
		if (pnpId != nullptr) {
			service.AddCharacteristic(pnpIdCharacteristic);
		}

		AddIfPresent(strings.manufacturerName, manufacturerName);
		AddIfPresent(strings.modelNumber, modelNumber);
		AddIfPresent(strings.serialNumber, serialNumber);
		AddIfPresent(strings.hardwareRevision, hardwareRevision);
		AddIfPresent(strings.firmwareRevision, firmwareRevision);
		AddIfPresent(strings.softwareRevision, softwareRevision);
	}


	// Adds the service to the table. A second call does nothing, and a started radio returns busy.
	ResultStatus Register(BLEAdapter& ble) {
		return ble.AddService(service);
	}


private:
	void AddIfPresent(const char *text, BLEAdapter::Characteristic& characteristic) {
		if (text != nullptr) {
			service.AddCharacteristic(characteristic);
		}
	}
};
