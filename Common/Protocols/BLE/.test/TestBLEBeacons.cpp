#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBLEAdapter.h"
#include <Protocols/BLE/AdvertisingDataBuilder.h>
#include <Protocols/BLE/EddystoneFrame.h>
#include <Protocols/BLE/IBeacon.h>

#include <array>
#include <cstddef>
#include <string_view>


// Host tests of the iBeacon and Eddystone frames. Every expected advertisement is written out byte by byte from the frame layout of
// the specification, not computed by the code under test. The flags are 02 01 06 in every frame here, and the Eddystone frames add the
// UUID list 03 03 AA FE before the service data.


namespace {


// The iBeacon of the proximity UUID E2C56DB5-DFFB-48D2-B060-D0F5A71096E0, major 1, minor 2 and power -59 dBm. The manufacturer data is
// 4C 00 for Apple, 02 15 for the type and the length, the UUID as written, the major and the minor big-endian, and the power.
void TestIBeaconFrame() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const BLEAdapter::Uuid uuid = BLEAdapter::Uuid::FromString("E2C56DB5-DFFB-48D2-B060-D0F5A71096E0");
	const std::array<uint8, 30> expected = {
		0x02, 0x01, 0x06,
		0x1A, 0xFF, 0x4C, 0x00, 0x02, 0x15,
		0xE2, 0xC5, 0x6D, 0xB5, 0xDF, 0xFB, 0x48, 0xD2, 0xB0, 0x60, 0xD0, 0xF5, 0xA7, 0x10, 0x96, 0xE0,
		0x00, 0x01,
		0x00, 0x02,
		0xC5,
	};

	VHAL_CHECK(IBeacon::Build(builder, uuid, 1, 2, -59) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// A UUID that is not 16 bytes is refused before the builder is changed, so the flags written before stay.
void TestIBeaconRefusesShortUuid() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 3> before = { 0x02, 0x01, 0x06 };
	VHAL_CHECK(builder.AddFlags(0x06) == ResultStatus::ok);

	VHAL_CHECK(IBeacon::Build(builder, BLEAdapter::Uuid(0x180A), 1, 2, -59) == ResultStatus::invalidParameter);
	VHAL_CHECK(SameBytes(builder.Data(), before));
}


// The Eddystone UID with the namespace 01..0A, the instance A1..A6 and the transmit power -20 dBm (EC). The frame is 00 (type), the power,
// the 10-byte namespace, the 6-byte instance and two reserved zero bytes: 20 bytes, in service data of 0xFEAA.
void TestEddystoneUniqueIdentifier() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 10> namespaceIdentifier = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A };
	const std::array<uint8, 6> instanceIdentifier = { 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6 };
	const std::array<uint8, 31> expected = {
		0x02, 0x01, 0x06,
		0x03, 0x03, 0xAA, 0xFE,
		0x17, 0x16, 0xAA, 0xFE,
		0x00, 0xEC,
		0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
		0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
		0x00, 0x00,
	};

	VHAL_CHECK(EddystoneFrame::BuildUniqueIdentifier(builder, namespaceIdentifier, instanceIdentifier, -20) == ResultStatus::ok);
	VHAL_CHECK(builder.GetSize() == 31);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// https://www.example.com/: the scheme 01 for https://www., the letters of example, then 00 for .com/.
void TestEddystoneUrlWithSchemeAndEnding() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 22> expected = {
		0x02, 0x01, 0x06,
		0x03, 0x03, 0xAA, 0xFE,
		0x0E, 0x16, 0xAA, 0xFE,
		0x10, 0xEC,
		0x01,
		0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65,
		0x00,
	};

	VHAL_CHECK(EddystoneFrame::BuildUniformResourceLocator(builder, "https://www.example.com/", -20) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// http://www.a.org: the scheme 00 takes http://www., the a is 61, and .org is 08 (no slash, so not 01).
void TestEddystoneUrlWwwSchemeAndOrgWithoutSlash() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 16> expected = {
		0x02, 0x01, 0x06,
		0x03, 0x03, 0xAA, 0xFE,
		0x08, 0x16, 0xAA, 0xFE,
		0x10, 0x00,
		0x00,
		0x61, 0x08,
	};

	VHAL_CHECK(EddystoneFrame::BuildUniformResourceLocator(builder, "http://www.a.org", 0) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// http://a.com/: the scheme 02 takes http://, and .com/ is 00.
void TestEddystoneUrlSlashEndingBeatsShortEnding() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 16> expected = {
		0x02, 0x01, 0x06,
		0x03, 0x03, 0xAA, 0xFE,
		0x08, 0x16, 0xAA, 0xFE,
		0x10, 0x00,
		0x02,
		0x61, 0x00,
	};

	VHAL_CHECK(EddystoneFrame::BuildUniformResourceLocator(builder, "http://a.com/", 0) == ResultStatus::ok);
	VHAL_CHECK(builder.GetSize() == 16);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// The longest URL is http:// and 17 bytes, which makes the advertisement exactly 31 bytes.
void TestEddystoneUrlAtLimitFits() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);

	VHAL_CHECK(EddystoneFrame::BuildUniformResourceLocator(builder, "http://abcdefghijklmnopq", -20) == ResultStatus::ok);
	VHAL_CHECK(builder.GetSize() == 31);
}


// One byte more than 17 is refused, and the builder keeps the flags written before the call. An unknown scheme is refused the same way.
void TestEddystoneUrlRefusals() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 3> before = { 0x02, 0x01, 0x06 };
	VHAL_CHECK(builder.AddFlags(0x06) == ResultStatus::ok);

	VHAL_CHECK(EddystoneFrame::BuildUniformResourceLocator(builder, "http://abcdefghijklmnopqr", -20) == ResultStatus::invalidParameter);
	VHAL_CHECK(SameBytes(builder.Data(), before));

	VHAL_CHECK(EddystoneFrame::BuildUniformResourceLocator(builder, "ftp://x", -20) == ResultStatus::invalidParameter);
	VHAL_CHECK(SameBytes(builder.Data(), before));
}


// The telemetry: frame type 20, version 00, battery 3000 mV as 0B B8, temperature 25.0 C as 8.8 fixed point 0x1900, 258 advertisements as
// 00 00 01 02, and 20000 tenths of a second (2000 s) as 00 00 4E 20. The frame is 14 bytes, the service data 16 with its UUID.
void TestEddystoneTelemetry() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 25> expected = {
		0x02, 0x01, 0x06,
		0x03, 0x03, 0xAA, 0xFE,
		0x11, 0x16, 0xAA, 0xFE,
		0x20, 0x00,
		0x0B, 0xB8,
		0x19, 0x00,
		0x00, 0x00, 0x01, 0x02,
		0x00, 0x00, 0x4E, 0x20,
	};

	VHAL_CHECK(EddystoneFrame::BuildTelemetry(builder, 3000, 0x1900, 258, 20000) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// A beacon with no temperature sensor reports 0x8000, which is the value of temperatureNotSupported.
void TestEddystoneTemperatureNotSupportedValue() {
	VHAL_CHECK(EddystoneFrame::temperatureNotSupported == -32768);
	VHAL_CHECK(EddystoneFrame::serviceUuid == 0xFEAA);
}


}


int main() {
	TestIBeaconFrame();
	TestIBeaconRefusesShortUuid();
	TestEddystoneUniqueIdentifier();
	TestEddystoneUrlWithSchemeAndEnding();
	TestEddystoneUrlWwwSchemeAndOrgWithoutSlash();
	TestEddystoneUrlSlashEndingBeatsShortEnding();
	TestEddystoneUrlAtLimitFits();
	TestEddystoneUrlRefusals();
	TestEddystoneTelemetry();
	TestEddystoneTemperatureNotSupportedValue();

	return VhalCheck::Finish("TestBLEBeacons");
}
