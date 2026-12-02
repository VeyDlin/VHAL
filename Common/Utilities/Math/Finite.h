#pragma once
#include <bit>
#include <concepts>
#include <cstdint>
#include <type_traits>


// Whether a float or double is a finite number: its exponent bits are not all ones, which is an infinity or a NaN. The bits are read as an
// integer, so the test calls no floating-point routine and makes no float compare: on a Cortex-M0+ (soft float) a compare costs more than
// the integer test. It is a constant expression too, so a compile-time check of an infinity is an ordinary static_assert.
template<typename T>
requires (std::same_as<T, float> || std::same_as<T, double>)
constexpr bool IsFinite(T value) {
	using Bits = std::conditional_t<std::same_as<T, float>, std::uint32_t, std::uint64_t>;
	constexpr Bits exponent = static_cast<Bits>(std::same_as<T, float> ? 0x7F800000ull : 0x7FF0000000000000ull);
	return (std::bit_cast<Bits>(value) & exponent) != exponent;
}
