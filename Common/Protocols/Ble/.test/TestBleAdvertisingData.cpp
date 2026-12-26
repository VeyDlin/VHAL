#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBleAdapter.h"
#include <Protocols/Ble/AdvertisingDataBuilder.h>

#include <array>
#include <cstddef>
#include <vector>


// Host tests of the advertising data builder. Each expected sequence is written out from the structure format: a length byte that
// counts the type and the value, a type byte, then the value. Multi-byte values are little-endian, and a 128-bit UUID is reversed.


namespace {


// The builder's data as a vector, for comparisons of a whole sequence.
std::vector<uint8> DataOf(const AdvertisingDataBuilder& builder) {
	std::span<const uint8> data = builder.Data();
	return std::vector<uint8>(data.begin(), data.end());
}


void TestFlags() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 3> expected = { 0x02, 0x01, 0x06 };

	VHAL_CHECK(builder.AddFlags(0x06) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


void TestCompleteAndShortName() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 6> complete = { 0x05, 0x09, 'V', 'H', 'A', 'L' };
	const std::array<uint8, 4> shortName = { 0x03, 0x08, 'V', 'H' };

	VHAL_CHECK(builder.AddCompleteName("VHAL") == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), complete));

	builder.Clear();
	VHAL_CHECK(builder.AddShortName("VH") == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), shortName));
}


// Two 16-bit UUIDs, 0x180A and 0x180F, each sent low byte first.
void TestUuids16() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint16, 2> uuids = { 0x180A, 0x180F };
	const std::array<uint8, 6> expected = { 0x05, 0x03, 0x0A, 0x18, 0x0F, 0x18 };

	VHAL_CHECK(builder.AddUuids16(uuids) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// An empty list writes nothing.
void TestEmptyUuidListWritesNothing() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint16, 0> uuids = {};

	VHAL_CHECK(builder.AddUuids16(uuids) == ResultStatus::ok);
	VHAL_CHECK(builder.GetSize() == 0);
}


// The 128-bit UUID 6E400001-B5A3-F393-E0A9-E50E24DCCA9E, written as 6E 40 00 01 ... 9E, is sent reversed: 9E first.
void TestUuid128IsReversed() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<BleAdapter::Uuid, 1> uuids = { "6E400001-B5A3-F393-E0A9-E50E24DCCA9E" };
	const std::array<uint8, 18> expected = {
		0x11, 0x07,
		0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0,
		0x93, 0xF3, 0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E,
	};

	VHAL_CHECK(builder.AddUuids128(uuids) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// A 128-bit list with a 16-bit UUID in it is refused, and nothing is written.
void TestUuid128RefusesWrongSize() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<BleAdapter::Uuid, 2> uuids = { BleAdapter::Uuid(0x180A), BleAdapter::Uuid(0x180F) };

	VHAL_CHECK(builder.AddUuids128(uuids) == ResultStatus::invalidParameter);
	VHAL_CHECK(builder.GetSize() == 0);
}


// Service data 0xFEAA with the bytes 00 F0: the UUID is low byte first.
void TestServiceData16() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 2> data = { 0x00, 0xF0 };
	const std::array<uint8, 6> expected = { 0x05, 0x16, 0xAA, 0xFE, 0x00, 0xF0 };

	VHAL_CHECK(builder.AddServiceData16(0xFEAA, data) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// Manufacturer data: company 0x004C is sent as 4C 00.
void TestManufacturerData() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 2> data = { 0x02, 0x15 };
	const std::array<uint8, 6> expected = { 0x05, 0xFF, 0x4C, 0x00, 0x02, 0x15 };

	VHAL_CHECK(builder.AddManufacturerData(0x004C, data) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// Transmit power of -12 dBm is the byte F4.
void TestTxPower() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 3> expected = { 0x02, 0x0A, 0xF4 };

	VHAL_CHECK(builder.AddTxPower(-12) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// Appearance 0x0340 is sent as 40 03.
void TestAppearance() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 4> expected = { 0x03, 0x19, 0x40, 0x03 };

	VHAL_CHECK(builder.AddAppearance(0x0340) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
}


// A name of 25 characters is 27 bytes, the flags are 3, and a transmit power of 3 more does not fit in the 31 bytes.
// The structure is refused, and the bytes that were written stay as they were, including the bytes past the length.
void TestOverflowLeavesBufferAsItWas() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const char name[] = "ABCDEFGHIJKLMNOPQRSTUVWXY";

	VHAL_CHECK(builder.AddCompleteName(name) == ResultStatus::ok);
	VHAL_CHECK(builder.AddFlags(0x06) == ResultStatus::ok);
	VHAL_CHECK(builder.GetSize() == 30);

	const std::array<uint8, 31> before = storage;
	VHAL_CHECK(builder.AddTxPower(-12) == ResultStatus::outOfRange);
	VHAL_CHECK(builder.GetSize() == 30);
	VHAL_CHECK(storage == before);
}


// A structure that fills the buffer exactly fits; one more byte does not.
void TestExactFitAndOneMore() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const char name[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ123";

	VHAL_CHECK(builder.AddCompleteName(name) == ResultStatus::ok);
	VHAL_CHECK(builder.GetSize() == 31);
	VHAL_CHECK(builder.GetFreeSize() == 0);
	VHAL_CHECK(builder.AddFlags(0x06) == ResultStatus::outOfRange);
	VHAL_CHECK(builder.GetSize() == 31);
}


// A list of 14 16-bit UUIDs is 30 bytes and fits; 15 is 32 bytes and does not, and the 14 stay.
void TestUuidListLimit() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	std::array<uint16, 14> fourteen = {};
	std::array<uint16, 15> fifteen = {};

	VHAL_CHECK(builder.AddUuids16(fourteen) == ResultStatus::ok);
	VHAL_CHECK(builder.GetSize() == 30);

	builder.Clear();
	VHAL_CHECK(builder.AddUuids16(fifteen) == ResultStatus::outOfRange);
	VHAL_CHECK(builder.GetSize() == 0);
}


// Structures add up in the order given, and Clear() empties the data without changing the buffer's size.
void TestSequenceAndClear() {
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<uint8, 10> expected = { 0x02, 0x01, 0x06, 0x03, 0x19, 0x40, 0x03, 0x02, 0x0A, 0xF4 };

	VHAL_CHECK(builder.AddFlags(0x06) == ResultStatus::ok);
	VHAL_CHECK(builder.AddAppearance(0x0340) == ResultStatus::ok);
	VHAL_CHECK(builder.AddTxPower(-12) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(builder.Data(), expected));
	VHAL_CHECK(DataOf(builder).size() == 10);
	builder.Clear();
	VHAL_CHECK(builder.GetSize() == 0);
	VHAL_CHECK(builder.GetFreeSize() == 31);
}


}


// A scanner finds a service in the data that a device sends. The bytes are written out as they go over the air, least significant byte first.
void TestAdvertisesService() {
	const BleAdapter::Uuid battery = 0x180F;
	const BleAdapter::Uuid serial = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
	const std::array<uint8, 11> shortList = { 0x02, 0x01, 0x06, 0x07, 0x03, 0x0A, 0x18, 0x0F, 0x18, 0x12, 0x18 };
	const std::array<uint8, 18> longList = {
		0x11, 0x07, 0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E
	};

	VHAL_CHECK(BleAdapter::AdvertisesService(shortList.data(), 11, battery));
	VHAL_CHECK(BleAdapter::AdvertisesService(shortList.data(), 11, 0x1812));
	VHAL_CHECK(!BleAdapter::AdvertisesService(shortList.data(), 11, 0x0F18));
	VHAL_CHECK(!BleAdapter::AdvertisesService(shortList.data(), 11, serial));
	VHAL_CHECK(BleAdapter::AdvertisesService(longList.data(), 18, serial));
	VHAL_CHECK(!BleAdapter::AdvertisesService(longList.data(), 18, "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"));
	VHAL_CHECK(!BleAdapter::AdvertisesService(longList.data(), 18, BleAdapter::Uuid()));

	// An incomplete list counts too, and data that is cut in the middle of the list does not.
	std::array<uint8, 18> incomplete = longList;
	incomplete[1] = 0x06;
	VHAL_CHECK(BleAdapter::AdvertisesService(incomplete.data(), 18, serial));
	VHAL_CHECK(!BleAdapter::AdvertisesService(longList.data(), 17, serial));

	// A list whose length is not a whole number of UUIDs gives the whole ones only.
	const std::array<uint8, 5> odd = { 0x04, 0x03, 0x0F, 0x18, 0x0A };
	VHAL_CHECK(BleAdapter::AdvertisesService(odd.data(), 5, battery));
	VHAL_CHECK(!BleAdapter::AdvertisesService(odd.data(), 5, 0x180A));

	// What the library's builder writes is found again.
	std::array<uint8, 31> storage = {};
	AdvertisingDataBuilder builder(storage);
	const std::array<BleAdapter::Uuid, 1> services = { serial };
	VHAL_CHECK(builder.AddUuids128(services) == ResultStatus::ok);
	VHAL_CHECK(BleAdapter::AdvertisesService(builder.Data().data(), static_cast<uint8>(builder.GetSize()), serial));
}


int main() {
	TestAdvertisesService();
	TestFlags();
	TestCompleteAndShortName();
	TestUuids16();
	TestEmptyUuidListWritesNothing();
	TestUuid128IsReversed();
	TestUuid128RefusesWrongSize();
	TestServiceData16();
	TestManufacturerData();
	TestTxPower();
	TestAppearance();
	TestOverflowLeavesBufferAsItWas();
	TestExactFitAndOneMore();
	TestUuidListLimit();
	TestSequenceAndClear();

	return VhalCheck::Finish("TestBLEAdvertisingData");
}
