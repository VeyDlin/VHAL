#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/USB/Class/HID/USBHidReportBuilder.h>
#include <array>
#include <cstddef>
#include <vector>
#include "FakeBLEAdapter.h"


// Shared by the BLE HID tests. The FakeBLEAdapter is in FakeBLEAdapter.h, next to the tests.


// The characteristics of a service, in the order of its table.
inline std::vector<BLEAdapter::Characteristic *> CharacteristicsOf(BLEAdapter::Service *service) {
	std::vector<BLEAdapter::Characteristic *> table;
	for (BLEAdapter::Characteristic *characteristic = service->characteristics; characteristic != nullptr; characteristic = characteristic->next) {
		table.push_back(characteristic);
	}

	return table;
}


// True when every property of the two sets is the same.
inline bool SameProperties(const BLEAdapter::Properties& actual, const BLEAdapter::Properties& expected) {
	return actual.read == expected.read
		&& actual.write == expected.write
		&& actual.writeWithoutResponse == expected.writeWithoutResponse
		&& actual.notify == expected.notify
		&& actual.indicate == expected.indicate;
}


// The USB boot descriptor with the report ID item inserted after its first six bytes: the usage page, the usage and the Application
// collection. That is where the BLE report map puts the ID, so the BLE map is the USB map with one item more per device.
template<std::size_t Size>
inline std::vector<uint8> WithReportId(const std::array<uint8, Size>& usbBytes, uint8 reportId) {
	constexpr std::size_t headerSize = 6;
	static_assert(Size > headerSize, "a USB boot descriptor is longer than its header");

	std::vector<uint8> bytes(usbBytes.begin(), usbBytes.begin() + headerSize);
	bytes.push_back(0x85);
	bytes.push_back(reportId);
	bytes.insert(bytes.end(), usbBytes.begin() + headerSize, usbBytes.end());
	return bytes;
}


// The first six bytes of a USB boot descriptor: a usage page, a usage and the start of an Application collection.
template<std::size_t Size>
inline bool HasApplicationHeader(const std::array<uint8, Size>& usbBytes, uint8 usagePage, uint8 usage) {
	return usbBytes.size() > 6
		&& usbBytes[0] == 0x05 && usbBytes[1] == usagePage
		&& usbBytes[2] == 0x09 && usbBytes[3] == usage
		&& usbBytes[4] == 0xA1 && usbBytes[5] == 0x01;
}
