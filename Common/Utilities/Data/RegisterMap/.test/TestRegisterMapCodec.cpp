#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/Data/RegisterMap/RegisterMapCodec.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>


// Expected bytes are hand-written from the byte table of the codec, not from the code under test.


template<std::size_t Size>
bool SameBytes(const std::array<uint8, Size>& actual, const std::array<uint8, Size>& expected) {
	return actual == expected;
}


// The integer codec is ByteOrderCodec: the same bytes and the same value for a width and an order.
template<typename Value, ByteOrder order>
bool CodecAgrees(Value value) {
	std::array<uint8, sizeof(Value)> bytes = ToBytes<order>(value);
	return bytes == ByteOrderCodec::ToBytes<Value, order>(value) && FromBytes<order, Value>(bytes) == ByteOrderCodec::FromBytes<Value, order>(bytes);
}


int main() {
	// uint16 0x1234: Modbus big-endian stream 12 34, VUB little-endian 34 12.
	SimCheck(SameBytes(ToBytes<ByteOrder::big>(static_cast<uint16>(0x1234)), std::array<uint8, 2>{ 0x12, 0x34 }));
	SimCheck(SameBytes(ToBytes<ByteOrder::little>(static_cast<uint16>(0x1234)), std::array<uint8, 2>{ 0x34, 0x12 }));

	// int16 -2: big FF FE, little FE FF.
	SimCheck(SameBytes(ToBytes<ByteOrder::big>(static_cast<int16>(-2)), std::array<uint8, 2>{ 0xFF, 0xFE }));
	SimCheck(SameBytes(ToBytes<ByteOrder::little>(static_cast<int16>(-2)), std::array<uint8, 2>{ 0xFE, 0xFF }));

	// uint32 0x12345678: big 12 34 56 78, little 78 56 34 12.
	SimCheck(SameBytes(ToBytes<ByteOrder::big>(static_cast<uint32>(0x12345678)), std::array<uint8, 4>{ 0x12, 0x34, 0x56, 0x78 }));
	SimCheck(SameBytes(ToBytes<ByteOrder::little>(static_cast<uint32>(0x12345678)), std::array<uint8, 4>{ 0x78, 0x56, 0x34, 0x12 }));

	// uint64 0x0102030405060708: big 01 .. 08, little 08 .. 01.
	SimCheck(SameBytes(ToBytes<ByteOrder::big>(static_cast<uint64>(0x0102030405060708ULL)), std::array<uint8, 8>{ 1, 2, 3, 4, 5, 6, 7, 8 }));
	SimCheck(SameBytes(ToBytes<ByteOrder::little>(static_cast<uint64>(0x0102030405060708ULL)), std::array<uint8, 8>{ 8, 7, 6, 5, 4, 3, 2, 1 }));

	// uint16[4] {1, 2, 3, 4}: each element in the byte order of the value.
	std::array<uint16, 4> words{ 1, 2, 3, 4 };
	SimCheck(SameBytes(ToBytes<ByteOrder::big>(words), std::array<uint8, 8>{ 0, 1, 0, 2, 0, 3, 0, 4 }));
	SimCheck(SameBytes(ToBytes<ByteOrder::little>(words), std::array<uint8, 8>{ 1, 0, 2, 0, 3, 0, 4, 0 }));

	// bool: one byte, 01 or 00.
	SimCheck(SameBytes(ToBytes<ByteOrder::big>(true), std::array<uint8, 1>{ 0x01 }));
	SimCheck(SameBytes(ToBytes<ByteOrder::little>(false), std::array<uint8, 1>{ 0x00 }));

	// One integer codec: every width and both orders give the bytes and the value that ByteOrderCodec gives.
	SimCheck((CodecAgrees<uint8, ByteOrder::big>(static_cast<uint8>(0xA5))));
	SimCheck((CodecAgrees<uint8, ByteOrder::little>(static_cast<uint8>(0xA5))));
	SimCheck((CodecAgrees<uint16, ByteOrder::big>(static_cast<uint16>(0xBEEF))));
	SimCheck((CodecAgrees<uint16, ByteOrder::little>(static_cast<uint16>(0xBEEF))));
	SimCheck((CodecAgrees<int16, ByteOrder::big>(static_cast<int16>(-2))));
	SimCheck((CodecAgrees<int32, ByteOrder::little>(static_cast<int32>(-70000))));
	SimCheck((CodecAgrees<uint32, ByteOrder::big>(static_cast<uint32>(0x12345678U))));
	SimCheck((CodecAgrees<uint64, ByteOrder::little>(static_cast<uint64>(0x0102030405060708ULL))));

	// The reverse direction reads the same values back.
	std::array<uint8, 4> wire{ 0x12, 0x34, 0x56, 0x78 };
	SimCheck((FromBytes<ByteOrder::big, uint32>(wire) == 0x12345678U));
	SimCheck((FromBytes<ByteOrder::little, uint32>(wire) == 0x78563412U));

	std::array<uint8, 2> negative{ 0xFF, 0xFE };
	SimCheck((FromBytes<ByteOrder::big, int16>(negative) == -2));

	std::array<uint8, 8> stream{ 0, 1, 0, 2, 0, 3, 0, 4 };
	std::array<uint16, 4> decoded = FromBytes<ByteOrder::big, std::array<uint16, 4>>(stream);
	SimCheck(decoded[0] == 1 && decoded[1] == 2 && decoded[2] == 3 && decoded[3] == 4);

	std::array<uint8, 1> flag{ 0x01 };
	SimCheck((FromBytes<ByteOrder::big, bool>(flag)));

	std::printf("register map codec: %d failed checks\n", simFailures);
	return simFailures;
}
