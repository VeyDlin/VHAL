#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBleAdapter.h"
#include <Protocols/Ble/TypedCharacteristic.h>

#include <array>
#include <cstdint>


// Host tests of TypedCharacteristic. Each expected byte sequence is written out from the on-air format: little-endian, the low byte
// first, and a two's-complement value for a negative integer.


namespace {


enum class Mode : uint16 {
	fast = 0x0102
};


struct Pair {
	uint16 first;
	uint16 second;
};


// A 16-bit integer is sent low byte first, and the stored bytes are the bytes on the air.
void TestUint16IsLittleEndian() {
	TypedCharacteristic<uint16> characteristic(BleAdapter::Uuid(0x2A6E), { .read = true });
	const std::array<uint8, 2> expected = { 0x34, 0x12 };

	VHAL_CHECK(characteristic.Set(0x1234) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(ValueOf(characteristic), expected));
	VHAL_CHECK(characteristic.Get().ValueOr(0) == 0x1234);
}


// A negative integer is its two's-complement bytes, low byte first.
void TestInt32IsTwosComplementLittleEndian() {
	TypedCharacteristic<int32> characteristic(BleAdapter::Uuid(0x2A6E), { .read = true });
	const std::array<uint8, 4> expected = { 0xFE, 0xFF, 0xFF, 0xFF };

	VHAL_CHECK(characteristic.Set(-2) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(ValueOf(characteristic), expected));
	VHAL_CHECK(characteristic.Get().ValueOr(0) == -2);
}


// An enum is sent as its underlying integer, low byte first.
void TestEnumIsLittleEndian() {
	TypedCharacteristic<Mode> characteristic(BleAdapter::Uuid(0x2A6E), { .read = true });
	const std::array<uint8, 2> expected = { 0x02, 0x01 };

	VHAL_CHECK(characteristic.Set(Mode::fast) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(ValueOf(characteristic), expected));
	VHAL_CHECK(characteristic.Get().ValueOr(Mode::fast) == Mode::fast);
}


// A struct is sent in its memory layout, which on a little-endian host puts each field low byte first, in declaration order.
void TestStructIsMemoryLayout() {
	TypedCharacteristic<Pair> characteristic(BleAdapter::Uuid(0x2A6E), { .read = true });
	const std::array<uint8, 4> expected = { 0x02, 0x01, 0x04, 0x03 };

	VHAL_CHECK(characteristic.Set(Pair{ .first = 0x0102, .second = 0x0304 }) == ResultStatus::ok);
	VHAL_CHECK(SameBytes(ValueOf(characteristic), expected));
	Result<Pair> read = characteristic.Get();
	VHAL_CHECK(static_cast<bool>(read));
	VHAL_CHECK((*read).first == 0x0102);
	VHAL_CHECK((*read).second == 0x0304);
}


// A new characteristic holds zero of its type, so a read before any Set() is one full value of zero.
void TestNewCharacteristicHoldsZero() {
	TypedCharacteristic<uint32> characteristic(BleAdapter::Uuid(0x2A6E), { .read = true });
	const std::array<uint8, 4> expected = { 0x00, 0x00, 0x00, 0x00 };

	VHAL_CHECK(SameBytes(ValueOf(characteristic), expected));
	VHAL_CHECK(characteristic.Get().ValueOr(1) == 0);
}


// The UUID of a helper takes a literal, and a 16-bit literal is the same UUID as the number form.
void TestUuidTakesALiteral() {
	TypedCharacteristic<uint16> characteristic("2A6E", { .read = true });
	VHAL_CHECK(characteristic.uuid == BleAdapter::Uuid(0x2A6E));

	TypedCharacteristic<uint16> full("6E400002-B5A3-F393-E0A9-E50E24DCCA9E", { .read = true });
	VHAL_CHECK(full.uuid == BleAdapter::Uuid::FromString("6E400002-B5A3-F393-E0A9-E50E24DCCA9E"));
}


// A stored length that is not the size of T is invalidData, and the value is not read.
void TestGetRefusesWrongLength() {
	TypedCharacteristic<uint16> characteristic(BleAdapter::Uuid(0x2A6E), { .read = true, .write = true });
	characteristic.SetLength(1);

	Result<uint16> read = characteristic.Get();
	VHAL_CHECK(!static_cast<bool>(read));
}


}


int main() {
	TestUint16IsLittleEndian();
	TestInt32IsTwosComplementLittleEndian();
	TestEnumIsLittleEndian();
	TestStructIsMemoryLayout();
	TestNewCharacteristicHoldsZero();
	TestGetRefusesWrongLength();
	TestUuidTakesALiteral();

	return VhalCheck::Finish("TestBLETypedCharacteristic");
}
