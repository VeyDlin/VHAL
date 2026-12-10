#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBLEAdapter.h"
#include "HidTestHelpers.h"
#include <Protocols/BLE/AdvertisingDataBuilder.h>
#include <Protocols/BLE/HID/HidAdvertising.h>
#include <Protocols/BLE/HID/HidService.h>
#include <Protocols/USB/Class/HID/USBHidReportBuilder.h>
#include <array>
#include <vector>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// Host tests of the HID over GATT service. The expected values are the ones of the references: the UUIDs and the HID Information bytes of
// ESP-IDF's ble_hidd.c and esp_gatt_defs.h, the Report Reference bytes of the nRF8001 driver's BLEHIDReportReferenceDescriptor.h, and the
// report map of the USB builder with the report ID added. Nothing is computed by the code under test.


namespace {


using KeyboardService = HidService<true, false, false>;
using MouseService = HidService<false, true, false>;
using ConsumerService = HidService<false, false, true>;
using AllService = HidService<true, true, true>;

// The USB boot descriptors of the three devices, built by USBHidReportBuilder.
using UsbBootKeyboard = USBHidReportDescriptor<+[] { return USBHidReportBuilder::BootKeyboard(); }>;
using UsbBootMouse = USBHidReportDescriptor<+[] { return USBHidReportBuilder::BootMouse(); }>;
using UsbConsumerControl = USBHidReportDescriptor<+[] { return USBHidReportBuilder::ConsumerControl(); }>;


// The GATT table of a keyboard alone: HID Information, Report Map, Control Point, the keyboard input and the keyboard output.
void TestKeyboardTableUuidsAndProperties() {
	FakeBLEAdapter ble;
	KeyboardService hid;
	VHAL_CHECK(hid.Register(ble) == ResultStatus::ok);

	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x1812));
	VHAL_CHECK(service != nullptr);
	if (service == nullptr) {
		return;
	}

	std::vector<BLEAdapter::Characteristic *> table = CharacteristicsOf(service);
	VHAL_CHECK(table.size() == 5);
	if (table.size() != 5) {
		return;
	}

	VHAL_CHECK(table[0]->uuid == BLEAdapter::Uuid(0x2A4A));
	VHAL_CHECK(SameProperties(table[0]->properties, BLEAdapter::Properties{ .read = true }));

	VHAL_CHECK(table[1]->uuid == BLEAdapter::Uuid(0x2A4B));
	VHAL_CHECK(SameProperties(table[1]->properties, BLEAdapter::Properties{ .read = true }));
	VHAL_CHECK(table[1]->IsConstant());

	VHAL_CHECK(table[2]->uuid == BLEAdapter::Uuid(0x2A4C));
	VHAL_CHECK(SameProperties(table[2]->properties, BLEAdapter::Properties{ .writeWithoutResponse = true }));

	VHAL_CHECK(table[3]->uuid == BLEAdapter::Uuid(0x2A4D));
	VHAL_CHECK(SameProperties(table[3]->properties, BLEAdapter::Properties{ .read = true, .notify = true }));
	VHAL_CHECK(table[3]->GetCapacity() == 8);

	VHAL_CHECK(table[4]->uuid == BLEAdapter::Uuid(0x2A4D));
	VHAL_CHECK(SameProperties(table[4]->properties, BLEAdapter::Properties{ .read = true, .write = true, .writeWithoutResponse = true }));
	VHAL_CHECK(table[4]->GetCapacity() == 1);
}


// Every characteristic and every descriptor of the table is Encrypted, read and write.
void TestEverythingIsEncrypted() {
	FakeBLEAdapter ble;
	AllService hid;
	VHAL_CHECK(hid.Register(ble) == ResultStatus::ok);

	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x1812));
	VHAL_CHECK(service != nullptr);
	if (service == nullptr) {
		return;
	}

	for (BLEAdapter::Characteristic *characteristic : CharacteristicsOf(service)) {
		VHAL_CHECK(characteristic->readSecurity == BLEAdapter::Security::Encrypted);
		VHAL_CHECK(characteristic->writeSecurity == BLEAdapter::Security::Encrypted);
		for (BLEAdapter::Descriptor *descriptor = characteristic->descriptors; descriptor != nullptr; descriptor = descriptor->next) {
			VHAL_CHECK(descriptor->readSecurity == BLEAdapter::Security::Encrypted);
			VHAL_CHECK(descriptor->writeSecurity == BLEAdapter::Security::Encrypted);
		}
	}
}


// The combined device has seven characteristics: the four fixed ones, then keyboard input and output, mouse input and consumer input.
void TestCombinedTableHasEveryReport() {
	FakeBLEAdapter ble;
	AllService hid;
	VHAL_CHECK(hid.Register(ble) == ResultStatus::ok);

	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x1812));
	VHAL_CHECK(service != nullptr);
	if (service == nullptr) {
		return;
	}

	std::vector<BLEAdapter::Characteristic *> table = CharacteristicsOf(service);
	VHAL_CHECK(table.size() == 7);
	if (table.size() != 7) {
		return;
	}

	VHAL_CHECK(table[3]->uuid == BLEAdapter::Uuid(0x2A4D));
	VHAL_CHECK(table[4]->uuid == BLEAdapter::Uuid(0x2A4D));
	VHAL_CHECK(table[5]->uuid == BLEAdapter::Uuid(0x2A4D));
	VHAL_CHECK(table[6]->uuid == BLEAdapter::Uuid(0x2A4D));
	VHAL_CHECK(table[3]->GetCapacity() == 8);
	VHAL_CHECK(table[4]->GetCapacity() == 1);
	VHAL_CHECK(table[5]->GetCapacity() == 4);
	VHAL_CHECK(table[6]->GetCapacity() == 2);
}


// A mouse alone has no keyboard characteristic: the table is the three fixed ones and one report.
void TestMouseAloneHasOneReport() {
	FakeBLEAdapter ble;
	MouseService hid;
	VHAL_CHECK(hid.Register(ble) == ResultStatus::ok);

	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x1812));
	VHAL_CHECK(service != nullptr);
	if (service != nullptr) {
		VHAL_CHECK(CharacteristicsOf(service).size() == 4);
	}
}


// The Report Reference is the report ID, then the type (1 input, 2 output). The keyboard's output report is ID 1 of type 2.
void TestReportReferences() {
	FakeBLEAdapter ble;
	AllService hid;
	VHAL_CHECK(hid.Register(ble) == ResultStatus::ok);

	BLEAdapter::Service *service = ble.FindService(BLEAdapter::Uuid(0x1812));
	VHAL_CHECK(service != nullptr);
	if (service == nullptr) {
		return;
	}

	std::vector<BLEAdapter::Characteristic *> table = CharacteristicsOf(service);
	if (table.size() != 7) {
		VHAL_CHECK(table.size() == 7);
		return;
	}

	const std::array<uint8, 2> keyboardInput = { 0x01, 0x01 };
	const std::array<uint8, 2> keyboardOutput = { 0x01, 0x02 };
	const std::array<uint8, 2> mouseInput = { 0x02, 0x01 };
	const std::array<uint8, 2> consumerInput = { 0x03, 0x01 };
	const std::array<std::array<uint8, 2>, 4> expected = { keyboardInput, keyboardOutput, mouseInput, consumerInput };

	for (std::size_t index = 0; index < 4; index++) {
		BLEAdapter::Characteristic *report = table[index + 3];
		VHAL_CHECK(report->descriptors != nullptr);
		if (report->descriptors == nullptr) {
			continue;
		}

		BLEAdapter::Descriptor *reference = report->descriptors;
		VHAL_CHECK(reference->uuid == BLEAdapter::Uuid(0x2908));
		VHAL_CHECK(reference->next == nullptr);
		VHAL_CHECK(SameBytes(ValueOf(*reference), expected[index]));
	}
}


// HID Information: bcdHID 0x0111 little-endian, country 0, flags 0x03 (RemoteWake and NormallyConnectable).
void TestHidInformationBytes() {
	FakeBLEAdapter ble;
	KeyboardService hid;
	VHAL_CHECK(hid.Register(ble) == ResultStatus::ok);

	BLEAdapter::Characteristic *information = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A4A));
	VHAL_CHECK(information != nullptr);
	if (information != nullptr) {
		const std::array<uint8, 4> expected = { 0x11, 0x01, 0x00, 0x03 };
		VHAL_CHECK(SameBytes(ValueOf(*information), expected));
	}
}


// The report map of each device is the USB boot descriptor, with the report ID item after its Application collection.
void TestReportMapIsTheUsbDescriptorWithIds() {
	{
		FakeBLEAdapter ble;
		KeyboardService hid;
		hid.Register(ble);
		BLEAdapter::Characteristic *map = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A4B));
		VHAL_CHECK(map != nullptr);
		VHAL_CHECK(HasApplicationHeader(UsbBootKeyboard::Bytes, 0x01, 0x06));
		if (map != nullptr) {
			const std::vector<uint8> expected = WithReportId(UsbBootKeyboard::Bytes, 0x01);
			VHAL_CHECK(SameBytes(ValueOf(*map), expected));
		}
	}

	{
		FakeBLEAdapter ble;
		MouseService hid;
		hid.Register(ble);
		BLEAdapter::Characteristic *map = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A4B));
		VHAL_CHECK(map != nullptr);
		VHAL_CHECK(HasApplicationHeader(UsbBootMouse::Bytes, 0x01, 0x02));
		if (map != nullptr) {
			const std::vector<uint8> expected = WithReportId(UsbBootMouse::Bytes, 0x02);
			VHAL_CHECK(SameBytes(ValueOf(*map), expected));
		}
	}

	{
		FakeBLEAdapter ble;
		ConsumerService hid;
		hid.Register(ble);
		BLEAdapter::Characteristic *map = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A4B));
		VHAL_CHECK(map != nullptr);
		VHAL_CHECK(HasApplicationHeader(UsbConsumerControl::Bytes, 0x0C, 0x01));
		if (map != nullptr) {
			const std::vector<uint8> expected = WithReportId(UsbConsumerControl::Bytes, 0x03);
			VHAL_CHECK(SameBytes(ValueOf(*map), expected));
		}
	}
}


// The combined map is the three USB descriptors with their IDs, one after the other, keyboard first.
void TestCombinedReportMapIsTheThreeDescriptors() {
	FakeBLEAdapter ble;
	AllService hid;
	hid.Register(ble);
	BLEAdapter::Characteristic *map = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A4B));
	VHAL_CHECK(map != nullptr);
	if (map == nullptr) {
		return;
	}

	std::vector<uint8> expected = WithReportId(UsbBootKeyboard::Bytes, 0x01);
	const std::vector<uint8> mouse = WithReportId(UsbBootMouse::Bytes, 0x02);
	const std::vector<uint8> consumer = WithReportId(UsbConsumerControl::Bytes, 0x03);
	expected.insert(expected.end(), mouse.begin(), mouse.end());
	expected.insert(expected.end(), consumer.begin(), consumer.end());
	VHAL_CHECK(SameBytes(ValueOf(*map), expected));
}


// The report map is a constant in flash: a write is refused, and the table keeps its bytes.
void TestReportMapIsReadOnly() {
	FakeBLEAdapter ble;
	KeyboardService hid;
	hid.Register(ble);
	BLEAdapter::Characteristic *map = ble.FindCharacteristic(BLEAdapter::Uuid(0x2A4B));
	VHAL_CHECK(map != nullptr);
	if (map != nullptr) {
		VHAL_CHECK(map->IsConstant());
		const std::array<uint8, 1> junk = { 0xEE };
		VHAL_CHECK(ble.RemoteWrite(*map, junk, 0) == ResultStatus::notSupported);
	}
}


// No report is sent before the host subscribes. The value is stored, so a host that subscribes later reads it, and a subscription
// starts the notifications and the onSubscription callback reports it.
void TestNoNotificationBeforeSubscription() {
	FakeBLEAdapter ble;
	KeyboardService hid;
	hid.Register(ble);
	ble.SetStarted(true);

	HidKeyboardInputReport& input = hid.KeyboardInput();
	bool reported = false;
	bool subscribedState = false;
	input.onSubscription = [&reported, &subscribedState](bool subscribed) {
		reported = true;
		subscribedState = subscribed;
	};

	const std::array<uint8, 8> report = { 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 };
	VHAL_CHECK(input.Send(ble, report) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 0);
	VHAL_CHECK(!input.IsSubscribed());

	BLEAdapter::Characteristic& characteristic = input.GetCharacteristic();
	characteristic.onSubscribe(0, true, false);
	VHAL_CHECK(reported);
	VHAL_CHECK(subscribedState);
	VHAL_CHECK(input.IsSubscribed());
	VHAL_CHECK(input.Send(ble, report) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 1);

	characteristic.onSubscribe(0, false, false);
	VHAL_CHECK(!subscribedState);
	VHAL_CHECK(input.Send(ble, report) == ResultStatus::ok);
	VHAL_CHECK(ble.notifyCalls == 1);
}


// The advertising data of the HID device: the complete 16-bit list with 0x1812, and the keyboard appearance 0x03C1 (little-endian).
void TestAdvertisingDataCarriesTheHidService() {
	std::array<uint8, BLEAdapter::maxLegacyDataSize> storage = {};
	AdvertisingDataBuilder advertising(storage);
	VHAL_CHECK(HidAdvertising::AddServiceUuid(advertising) == ResultStatus::ok);
	VHAL_CHECK(advertising.AddAppearance(HidAdvertising::appearanceKeyboard) == ResultStatus::ok);

	const std::array<uint8, 8> expected = { 0x03, 0x03, 0x12, 0x18, 0x03, 0x19, 0xC1, 0x03 };
	VHAL_CHECK(SameBytes(advertising.Data(), expected));
}


}


int main() {
	TestKeyboardTableUuidsAndProperties();
	TestEverythingIsEncrypted();
	TestCombinedTableHasEveryReport();
	TestMouseAloneHasOneReport();
	TestReportReferences();
	TestHidInformationBytes();
	TestReportMapIsTheUsbDescriptorWithIds();
	TestCombinedReportMapIsTheThreeDescriptors();
	TestReportMapIsReadOnly();
	TestNoNotificationBeforeSubscription();
	TestAdvertisingDataCarriesTheHidService();

	return VhalCheck::Finish("TestBLEHidService");
}
