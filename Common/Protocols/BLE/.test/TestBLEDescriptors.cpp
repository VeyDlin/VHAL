#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBLEAdapter.h"
#include <Protocols/BLE/CharacteristicUserDescription.h>
#include <Protocols/BLE/PresentationFormatDescriptor.h>

#include <array>
#include <cstring>


// Host tests of the user description (0x2901) and the presentation format (0x2904) descriptors. The expected bytes are written out
// from the formats of the specification: the presentation format is seven bytes, the format, the exponent, the unit, the namespace
// and the description, the last two little-endian.


namespace {


// The descriptor of a characteristic is the first one of its list, and the descriptors of a characteristic are linked from it.
bool IsOnlyDescriptor(const BLEAdapter::Characteristic& characteristic, const BLEAdapter::Descriptor& descriptor) {
	return characteristic.descriptors == &descriptor && descriptor.next == nullptr;
}


// The user description is the text, with no terminating zero, and it is read-only.
void TestUserDescriptionIsTheTextReadOnly() {
	CharacteristicUserDescription description("Temperature");
	const char expectedText[] = "Temperature";

	VHAL_CHECK(description.uuid == BLEAdapter::Uuid(0x2901));
	VHAL_CHECK(description.IsConstant());
	VHAL_CHECK(description.GetLength() == 11);
	VHAL_CHECK(SameBytes(ValueOf(description), std::span<const uint8>(reinterpret_cast<const uint8*>(expectedText), 11)));
	VHAL_CHECK(description.permissions.read);
	VHAL_CHECK(!description.permissions.write);
	VHAL_CHECK(description.SetValue(reinterpret_cast<const uint8*>(expectedText), 4) == ResultStatus::notSupported);
}


// An empty text and a null text are both an empty value.
void TestUserDescriptionEmptyAndNull() {
	CharacteristicUserDescription empty("");
	CharacteristicUserDescription none(nullptr);

	VHAL_CHECK(empty.GetLength() == 0);
	VHAL_CHECK(none.GetLength() == 0);
}


// The user description is added to a characteristic, and the characteristic's list holds it.
void TestUserDescriptionAddsToCharacteristic() {
	BLEAdapter::CharacteristicStatic<4> characteristic(BLEAdapter::Uuid(0x2A1C), { .read = true });
	CharacteristicUserDescription description("Level");

	characteristic.AddDescriptor(description);
	VHAL_CHECK(IsOnlyDescriptor(characteristic, description));
}


// Temperature in hundredths of a degree: signed 16-bit, exponent -2, degree Celsius, the SIG namespace, and no description.
// Format 0x0E, exponent 0xFE, unit 0x272F as 2F 27, namespace 0x01, description 0x0000 as 00 00.
void TestPresentationFormatSint16Celsius() {
	using TemperatureFormat = PresentationFormatDescriptor<PresentationFormatCodes::formatSint16, -2, PresentationFormatCodes::unitDegreeCelsius>;
	TemperatureFormat format;
	const std::array<uint8, 7> expected = { 0x0E, 0xFE, 0x2F, 0x27, 0x01, 0x00, 0x00 };

	VHAL_CHECK(format.uuid == BLEAdapter::Uuid(0x2904));
	VHAL_CHECK(format.IsConstant());
	VHAL_CHECK(format.GetLength() == TemperatureFormat::encodedSize);
	VHAL_CHECK(SameBytes(ValueOf(format), expected));
	VHAL_CHECK(format.permissions.read);
	VHAL_CHECK(!format.permissions.write);
}


// Percentage in whole numbers: unsigned 8-bit, exponent 0, percentage 0x27AD as AD 27, the SIG namespace, and the description 0x0102 as 02 01.
void TestPresentationFormatUint8PercentageWithDescription() {
	PresentationFormatDescriptor<
		PresentationFormatCodes::formatUint8,
		0,
		PresentationFormatCodes::unitPercentage,
		PresentationFormatCodes::namespaceBluetoothSig,
		0x0102> format;
	const std::array<uint8, 7> expected = { 0x04, 0x00, 0xAD, 0x27, 0x01, 0x02, 0x01 };

	VHAL_CHECK(SameBytes(ValueOf(format), expected));
}


// A negative exponent of -1 is 0xFF, and the unitless unit 0x2700 is 00 27.
void TestPresentationFormatUnitlessNegativeExponent() {
	PresentationFormatDescriptor<PresentationFormatCodes::formatUint16, -1, PresentationFormatCodes::unitUnitless> format;
	const std::array<uint8, 7> expected = { 0x06, 0xFF, 0x00, 0x27, 0x01, 0x00, 0x00 };

	VHAL_CHECK(SameBytes(ValueOf(format), expected));
}


// The format is added to a characteristic, and a write to it is refused.
void TestPresentationFormatAddsToCharacteristic() {
	BLEAdapter::CharacteristicStatic<2> characteristic(BLEAdapter::Uuid(0x2A19), { .read = true });
	PresentationFormatDescriptor<PresentationFormatCodes::formatUint8, 0, PresentationFormatCodes::unitPercentage> format;

	characteristic.AddDescriptor(format);
	VHAL_CHECK(IsOnlyDescriptor(characteristic, format));
	VHAL_CHECK(format.SetValue(reinterpret_cast<const uint8*>("x"), 1) == ResultStatus::notSupported);
}


}


int main() {
	TestUserDescriptionIsTheTextReadOnly();
	TestUserDescriptionEmptyAndNull();
	TestUserDescriptionAddsToCharacteristic();
	TestPresentationFormatSint16Celsius();
	TestPresentationFormatUint8PercentageWithDescription();
	TestPresentationFormatUnitlessNegativeExponent();
	TestPresentationFormatAddsToCharacteristic();

	return VhalCheck::Finish("TestBLEDescriptors");
}
