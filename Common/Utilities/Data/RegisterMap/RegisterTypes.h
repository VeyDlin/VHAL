#pragma once
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


// The byte order of a multi-byte value, in memory or on a wire. It is the one byte order of VHAL.
enum class ByteOrder : uint8 {
	little,
	big
};


// The access a register or a value allows.
enum class RegisterAccess : uint8 {
	Read,
	Write,
	ReadWrite
};


// What a map knows of one value, for a user protocol that lists them: the id, the size in bytes, the access, and whether a Modbus
// table holds it.
struct ValueInfo {
	uint16 id;
	std::size_t size;
	RegisterAccess access;
	bool hasModbus;
};


// The shape of a value: its element type and its element count. A scalar has itself as its element and a count of 1; an
// std::array has its element type and its size.
template<typename Value>
struct RegisterMapShape {
	using Element = Value;
	static constexpr bool isArray = false;
	static constexpr std::size_t count = 1;
};


template<typename Item, std::size_t Size>
struct RegisterMapShape<std::array<Item, Size>> {
	using Element = Item;
	static constexpr bool isArray = true;
	static constexpr std::size_t count = Size;
};
