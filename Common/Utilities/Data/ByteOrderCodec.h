#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterTypes.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// The integer byte codec of VHAL: the value of 1 to 8 bytes written and read in a byte order, with no run-time dependency on the host.
// It reaches no System header, so a translation unit that only encodes a value (a protocol client, a description) includes this one.
// ByteConverter derives from it, and its users keep the same names.
class ByteOrderCodec {
public:
	// Writes value at bytes[offset] in the given byte order. T is an integer of 1 to 8 bytes or an enum (by its underlying type).
	// The span form has no run-time bounds check: the caller checks the range. An access past the end of a std::array in a constant
	// expression does not compile.
	template<typename T, ByteOrder order>
	_AInline static constexpr void Put(std::span<uint8> bytes, std::size_t offset, T value) {
		Put<T, order>(bytes.data(), offset, value);
	}


	// The pointer form has no bounds check at all: the caller owns the range.
	template<typename T, ByteOrder order>
	_AInline static constexpr void Put(uint8* bytes, std::size_t offset, T value) {
		ValueCheck<T>();
		PutFixed<sizeof(T), order>(bytes, offset, Widen(value));
	}


	// Writes the low width bytes of value (width 1 to 8, a compile-time constant).
	template<std::size_t width, ByteOrder order>
	_AInline static constexpr void Put(std::span<uint8> bytes, std::size_t offset, uint64 value) {
		Put<width, order>(bytes.data(), offset, value);
	}


	template<std::size_t width, ByteOrder order>
	_AInline static constexpr void Put(uint8* bytes, std::size_t offset, uint64 value) {
		static_assert(width >= 1 && width <= 8, "ByteConverter: a width is 1 to 8 bytes");
		PutFixed<width, order>(bytes, offset, value);
	}


	// Writes the low width bytes of value, with a width of 1 to 8 given at run time. A width outside that range is undefined behaviour:
	// there is no run-time check, by design.
	template<ByteOrder order>
	_AInline static constexpr void Put(std::span<uint8> bytes, std::size_t offset, uint64 value, std::size_t width) {
		PutBytes(bytes.data(), offset, value, width, order);
	}


	template<ByteOrder order>
	_AInline static constexpr void Put(uint8* bytes, std::size_t offset, uint64 value, std::size_t width) {
		PutBytes(bytes, offset, value, width, order);
	}


	// Reads a value of type T from bytes[offset] in the given byte order. The same rules as Put apply.
	template<typename T, ByteOrder order>
	_AInline static constexpr T Get(std::span<const uint8> bytes, std::size_t offset) {
		return Get<T, order>(bytes.data(), offset);
	}


	template<typename T, ByteOrder order>
	_AInline static constexpr T Get(const uint8* bytes, std::size_t offset) {
		ValueCheck<T>();
		return FromWide<T>(GetFixed<sizeof(T), order>(bytes, offset));
	}


	// Reads width bytes (width 1 to 8, a compile-time constant) as a uint64.
	template<std::size_t width, ByteOrder order>
	_AInline static constexpr uint64 Get(std::span<const uint8> bytes, std::size_t offset) {
		return Get<width, order>(bytes.data(), offset);
	}


	template<std::size_t width, ByteOrder order>
	_AInline static constexpr uint64 Get(const uint8* bytes, std::size_t offset) {
		static_assert(width >= 1 && width <= 8, "ByteConverter: a width is 1 to 8 bytes");
		return GetFixed<width, order>(bytes, offset);
	}


	// Reads width bytes, with a width of 1 to 8 given at run time, as a uint64. A width outside that range is undefined behaviour:
	// there is no run-time check, by design.
	template<ByteOrder order>
	_AInline static constexpr uint64 Get(std::span<const uint8> bytes, std::size_t offset, std::size_t width) {
		return GetBytes(bytes.data(), offset, width, order);
	}


	template<ByteOrder order>
	_AInline static constexpr uint64 Get(const uint8* bytes, std::size_t offset, std::size_t width) {
		return GetBytes(bytes, offset, width, order);
	}


	// Encodes a value of type T as sizeof(T) bytes in the given byte order.
	template<typename T, ByteOrder order>
	_AInline static constexpr std::array<uint8, sizeof(T)> ToBytes(T value) {
		ValueCheck<T>();
		std::array<uint8, sizeof(T)> result{};
		PutFixed<sizeof(T), order>(result.data(), 0, Widen(value));
		return result;
	}


	// Decodes the first sizeof(T) bytes of an array or span in the given byte order. The span is not checked for its size.
	template<typename T, ByteOrder order>
	_AInline static constexpr T FromBytes(std::span<const uint8> bytes) {
		ValueCheck<T>();
		return FromWide<T>(GetFixed<sizeof(T), order>(bytes.data(), 0));
	}


private:
	// Compile-time checks of a value type. bool and floating-point types have no byte order here.
	template<typename T>
	_AInline static constexpr void ValueCheck() {
		if constexpr (std::is_same_v<T, bool>) {
			static_assert(sizeof(T) == 0, "ByteConverter: bool has no byte width; convert it to an integer type first");
		} else if constexpr (std::is_floating_point_v<T>) {
			static_assert(sizeof(T) == 0, "ByteConverter: floating-point values are not supported; convert them to an integer first");
		} else {
			static_assert(std::is_integral_v<T> || std::is_enum_v<T>, "ByteConverter: the value type is an integer or an enum");
			static_assert(sizeof(T) <= 8, "ByteConverter: the value type is 8 bytes or less");
		}
	}


	// The value as 64 bits, for the byte shifts. An enum is widened from its underlying type.
	template<typename T>
	_AInline static constexpr uint64 Widen(T value) {
		if constexpr (std::is_enum_v<T>) {
			return static_cast<uint64>(static_cast<std::underlying_type_t<T>>(value));
		} else {
			return static_cast<uint64>(value);
		}
	}


	// The inverse of Widen. The conversion of a larger unsigned value to a signed type wraps, which C++23 defines.
	template<typename T>
	_AInline static constexpr T FromWide(uint64 raw) {
		if constexpr (std::is_enum_v<T>) {
			return static_cast<T>(static_cast<std::underlying_type_t<T>>(raw));
		} else {
			return static_cast<T>(raw);
		}
	}


	// A constant width is unrolled by a fold, so each byte is one store and no loop is left, at any optimisation level. The width is
	// the element size of the value type, so the code for each width is the stores a hand-written writer would make.
	template<std::size_t width, ByteOrder order>
	_AInline static constexpr void PutFixed(uint8* bytes, std::size_t offset, uint64 value) {
		static_assert(width >= 1 && width <= 8, "ByteConverter: a width is 1 to 8 bytes");
		PutFixedAt<width, order, 0>(bytes, offset, value);
	}


	template<std::size_t width, ByteOrder order, std::size_t index>
	_AInline static constexpr void PutFixedAt(uint8* bytes, std::size_t offset, uint64 value) {
		if constexpr (index < width) {
			bytes[offset + (order == ByteOrder::little ? index : width - 1 - index)] = static_cast<uint8>(value >> (8 * index));
			PutFixedAt<width, order, index + 1>(bytes, offset, value);
		}
	}


	template<std::size_t width, ByteOrder order>
	_AInline static constexpr uint64 GetFixed(const uint8* bytes, std::size_t offset) {
		static_assert(width >= 1 && width <= 8, "ByteConverter: a width is 1 to 8 bytes");
		return GetFixedAt<width, order, 0>(bytes, offset);
	}


	template<std::size_t width, ByteOrder order, std::size_t index>
	_AInline static constexpr uint64 GetFixedAt(const uint8* bytes, std::size_t offset) {
		if constexpr (index < width) {
			uint64 part = static_cast<uint64>(bytes[offset + (order == ByteOrder::little ? index : width - 1 - index)]) << (8 * index);
			return part | GetFixedAt<width, order, index + 1>(bytes, offset);
		} else {
			return 0;
		}
	}


	// The byte shifts for a width given at run time: one loop, shared by every caller of that form.
	_AInline static constexpr void PutBytes(uint8* bytes, std::size_t offset, uint64 value, std::size_t width, ByteOrder order) {
		for (std::size_t index = 0; index < width; index++) {
			std::size_t position = order == ByteOrder::little ? index : width - 1 - index;
			bytes[offset + position] = static_cast<uint8>(value >> (8 * index));
		}
	}


	_AInline static constexpr uint64 GetBytes(const uint8* bytes, std::size_t offset, std::size_t width, ByteOrder order) {
		uint64 value = 0;
		for (std::size_t index = 0; index < width; index++) {
			std::size_t position = order == ByteOrder::little ? index : width - 1 - index;
			value |= static_cast<uint64>(bytes[offset + position]) << (8 * index);
		}
		return value;
	}
};
