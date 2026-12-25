#pragma once
#include <cstdint>
#include <span>
#include <string_view>


// The bytes of a text and the text of some bytes, over the same storage: no copy is made. The size is kept and the order of the bytes is
// the order of the characters, so AsBytes("abc") is the three bytes 'a', 'b' and 'c'. The result is valid as long as the text or the bytes
// are.
inline std::span<const std::uint8_t> AsBytes(std::string_view text) noexcept {
	return std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(text.data()), text.size());
}


inline std::string_view AsText(std::span<const std::uint8_t> bytes) noexcept {
	return std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size());
}
