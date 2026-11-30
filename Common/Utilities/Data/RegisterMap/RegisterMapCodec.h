#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterTypes.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// The codec of one value: an integer, a bool, or an std::array of them. Each element is written in the byte order given, and an
// array holds its elements one after another. The codec uses shifts only, so it is constexpr on any host.
//
//   ToBytes<ByteOrder::big>(static_cast<uint16>(0x1234))   is 12 34
//   ToBytes<ByteOrder::little>(static_cast<uint16>(0x1234)) is 34 12


// The bytes of a value, in the byte order given. A bool is one byte, 01 or 00.
template<ByteOrder order, typename Value>
constexpr std::array<uint8, sizeof(Value)> ToBytes(Value value) {
	std::array<uint8, sizeof(Value)> bytes{};
	if constexpr (RegisterMapShape<Value>::isArray) {
		using Element = typename RegisterMapShape<Value>::Element;
		for (std::size_t index = 0; index < RegisterMapShape<Value>::count; index++) {
			std::array<uint8, sizeof(Element)> part = ToBytes<order>(value[index]);
			for (std::size_t byte = 0; byte < sizeof(Element); byte++) {
				bytes[index * sizeof(Element) + byte] = part[byte];
			}
		}
	} else if constexpr (std::is_same_v<Value, bool>) {
		bytes[0] = static_cast<uint8>(value ? 1 : 0);
	} else {
		using Unsigned = std::make_unsigned_t<Value>;
		Unsigned raw = static_cast<Unsigned>(value);
		for (std::size_t index = 0; index < sizeof(Value); index++) {
			std::size_t position = order == ByteOrder::little ? index : sizeof(Value) - 1 - index;
			bytes[position] = static_cast<uint8>(raw >> (8 * index));
		}
	}
	return bytes;
}


// The value of its bytes, in the byte order given. bytes must hold at least sizeof(Value) bytes.
template<ByteOrder order, typename Value>
constexpr Value FromBytes(std::span<const uint8> bytes) {
	Value value{};
	if constexpr (RegisterMapShape<Value>::isArray) {
		using Element = typename RegisterMapShape<Value>::Element;
		for (std::size_t index = 0; index < RegisterMapShape<Value>::count; index++) {
			value[index] = FromBytes<order, Element>(bytes.subspan(index * sizeof(Element), sizeof(Element)));
		}
	} else if constexpr (std::is_same_v<Value, bool>) {
		value = bytes[0] != 0;
	} else {
		using Unsigned = std::make_unsigned_t<Value>;
		Unsigned raw = 0;
		for (std::size_t index = 0; index < sizeof(Value); index++) {
			std::size_t position = order == ByteOrder::little ? index : sizeof(Value) - 1 - index;
			raw = static_cast<Unsigned>(raw | static_cast<Unsigned>(static_cast<Unsigned>(bytes[position]) << (8 * index)));
		}
		value = static_cast<Value>(raw);
	}
	return value;
}
