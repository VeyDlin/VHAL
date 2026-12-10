#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/ConstantTextCharacteristic.h>


// The Device Information Service (0x180A). Each of the six strings is optional: a string that is nullptr has no characteristic in the
// table, so a peer does not see it. Every characteristic is a constant, read-only text in flash. The texts must outlive the service.
//
// The service is registered with Register() before the radio starts. Its table holds pointers into this object, so the object must
// not move, and it lives as long as the radio.
class DeviceInformationService {
public:
	static constexpr uint16 serviceUuid = 0x180A;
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


private:
	BLEAdapter::Service service;
	ConstantTextCharacteristic manufacturerName;
	ConstantTextCharacteristic modelNumber;
	ConstantTextCharacteristic serialNumber;
	ConstantTextCharacteristic hardwareRevision;
	ConstantTextCharacteristic firmwareRevision;
	ConstantTextCharacteristic softwareRevision;


public:
	explicit DeviceInformationService(const Strings& strings)
		: service(BLEAdapter::Uuid(serviceUuid)),
		manufacturerName(BLEAdapter::Uuid(manufacturerNameUuid), strings.manufacturerName),
		modelNumber(BLEAdapter::Uuid(modelNumberUuid), strings.modelNumber),
		serialNumber(BLEAdapter::Uuid(serialNumberUuid), strings.serialNumber),
		hardwareRevision(BLEAdapter::Uuid(hardwareRevisionUuid), strings.hardwareRevision),
		firmwareRevision(BLEAdapter::Uuid(firmwareRevisionUuid), strings.firmwareRevision),
		softwareRevision(BLEAdapter::Uuid(softwareRevisionUuid), strings.softwareRevision) {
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
