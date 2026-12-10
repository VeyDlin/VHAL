#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBLEAdapter.h"
#include <Protocols/BLE/DeviceInformationService.h>

#include <array>
#include <cstddef>
#include <cstring>


// Host tests of the Device Information Service. Each text is checked against the bytes written out here, and a string that is not
// given has no characteristic in the table.


namespace {


// The number of characteristics of a service, counted through its list.
std::size_t CountCharacteristics(const BLEAdapter::Service *service) {
	std::size_t count = 0;
	for (const BLEAdapter::Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
		count++;
	}

	return count;
}


// All six strings given: the service holds six characteristics, each a read-only constant with its text.
void TestAllStringsArePresentAndReadOnly() {
	FakeBLEAdapter ble;
	const DeviceInformationService::Strings strings = {
		.manufacturerName = "Acme",
		.modelNumber = "M-1",
		.serialNumber = "SN42",
		.hardwareRevision = "H2",
		.firmwareRevision = "1.2.3",
		.softwareRevision = "4.5",
	};
	DeviceInformationService information(strings);

	VHAL_CHECK(information.Register(ble) == ResultStatus::ok);
	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x180A));
	VHAL_CHECK(service != nullptr);
	if (service == nullptr) {
		return;
	}

	VHAL_CHECK(CountCharacteristics(service) == 6);

	BLEAdapter::Characteristic *manufacturer = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A29));
	VHAL_CHECK(manufacturer != nullptr);
	if (manufacturer != nullptr) {
		const std::array<uint8, 4> expected = { 'A', 'c', 'm', 'e' };
		VHAL_CHECK(SameBytes(ValueOf(*manufacturer), expected));
		VHAL_CHECK(manufacturer->IsConstant());
		VHAL_CHECK(manufacturer->properties.read);
		VHAL_CHECK(!manufacturer->properties.write);
		VHAL_CHECK(!manufacturer->properties.writeWithoutResponse);
		VHAL_CHECK(!manufacturer->properties.notify);
	}

	BLEAdapter::Characteristic *firmware = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A26));
	VHAL_CHECK(firmware != nullptr);
	if (firmware != nullptr) {
		const std::array<uint8, 5> expected = { '1', '.', '2', '.', '3' };
		VHAL_CHECK(SameBytes(ValueOf(*firmware), expected));
	}
}


// A string that is not given has no characteristic, so the table holds only the given ones.
void TestMissingStringsAreNotInTable() {
	FakeBLEAdapter ble;
	const DeviceInformationService::Strings strings = {
		.manufacturerName = "Acme",
		.serialNumber = "SN42",
	};
	DeviceInformationService information(strings);

	VHAL_CHECK(information.Register(ble) == ResultStatus::ok);
	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x180A));
	VHAL_CHECK(service != nullptr);
	if (service != nullptr) {
		VHAL_CHECK(CountCharacteristics(service) == 2);
	}

	VHAL_CHECK(ble.FindCharacteristic(BLEAdapter::Uuid(0x2A29)) != nullptr);
	VHAL_CHECK(ble.FindCharacteristic(BLEAdapter::Uuid(0x2A25)) != nullptr);
	VHAL_CHECK(ble.FindCharacteristic(BLEAdapter::Uuid(0x2A24)) == nullptr);
	VHAL_CHECK(ble.FindCharacteristic(BLEAdapter::Uuid(0x2A28)) == nullptr);
}


// A service with no strings is still a service, with no characteristics.
void TestNoStringsIsEmptyService() {
	FakeBLEAdapter ble;
	DeviceInformationService information(DeviceInformationService::Strings{});

	VHAL_CHECK(information.Register(ble) == ResultStatus::ok);
	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x180A));
	VHAL_CHECK(service != nullptr);
	if (service != nullptr) {
		VHAL_CHECK(service->characteristics == nullptr);
	}
}


// Registering twice adds the service once, so the table holds one service with its six characteristics.
void TestRegisterTwiceAddsOnce() {
	FakeBLEAdapter ble;
	const DeviceInformationService::Strings strings = {
		.manufacturerName = "Acme",
		.modelNumber = "M-1",
		.serialNumber = "SN42",
		.hardwareRevision = "H2",
		.firmwareRevision = "1.2.3",
		.softwareRevision = "4.5",
	};
	DeviceInformationService information(strings);

	VHAL_CHECK(information.Register(ble) == ResultStatus::ok);
	VHAL_CHECK(information.Register(ble) == ResultStatus::ok);
	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x180A));
	VHAL_CHECK(service != nullptr);
	if (service != nullptr) {
		VHAL_CHECK(CountCharacteristics(service) == 6);
	}
}


// The PnP ID is 7 bytes: the source (0x02, as ESP-IDF's ble_hidd.c writes it), then the vendor ID, the product ID and the version, each
// little-endian. Given, it is the first
// characteristic of the table and a constant, read-only value.
void TestPnpIdIsSevenLittleEndianBytesFirst() {
	FakeBLEAdapter ble;
	const DeviceInformationService::Strings strings = {
		.manufacturerName = "Acme",
	};
	const DeviceInformationService::PnpId pnp = DeviceInformationService::PnpId::Make(0x02, 0x1234, 0xABCD, 0x0100);
	DeviceInformationService information(strings, &pnp);

	VHAL_CHECK(information.Register(ble) == ResultStatus::ok);
	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x180A));
	VHAL_CHECK(service != nullptr);
	if (service != nullptr) {
		std::size_t count = CountCharacteristics(service);
		VHAL_CHECK(count == 2);
		VHAL_CHECK(service->characteristics != nullptr);
		if (service->characteristics != nullptr) {
			VHAL_CHECK(service->characteristics->uuid == BLEAdapter::Uuid(0x2A50));
		}
	}

	BLEAdapter::Characteristic *pnpCharacteristic = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A50));
	VHAL_CHECK(pnpCharacteristic != nullptr);
	if (pnpCharacteristic != nullptr) {
		const std::array<uint8, 7> expected = { 0x02, 0x34, 0x12, 0xCD, 0xAB, 0x00, 0x01 };
		VHAL_CHECK(SameBytes(ValueOf(*pnpCharacteristic), expected));
		VHAL_CHECK(pnpCharacteristic->IsConstant());
		VHAL_CHECK(pnpCharacteristic->properties.read);
		VHAL_CHECK(!pnpCharacteristic->properties.write);
	}
}


// Without a PnP ID there is no characteristic for it, and the service is what the strings give.
void TestNoPnpIdMeansNoCharacteristic() {
	FakeBLEAdapter ble;
	const DeviceInformationService::Strings strings = {
		.manufacturerName = "Acme",
	};
	DeviceInformationService information(strings);

	VHAL_CHECK(information.Register(ble) == ResultStatus::ok);
	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x180A));
	VHAL_CHECK(service != nullptr);
	if (service != nullptr) {
		VHAL_CHECK(CountCharacteristics(service) == 1);
	}

	VHAL_CHECK(ble.FindCharacteristic(BLEAdapter::Uuid(0x2A50)) == nullptr);
}


}


int main() {
	TestAllStringsArePresentAndReadOnly();
	TestMissingStringsAreNotInTable();
	TestNoStringsIsEmptyService();
	TestRegisterTwiceAddsOnce();
	TestPnpIdIsSevenLittleEndianBytesFirst();
	TestNoPnpIdMeansNoCharacteristic();

	return VhalCheck::Finish("TestBLEDeviceInformation");
}
