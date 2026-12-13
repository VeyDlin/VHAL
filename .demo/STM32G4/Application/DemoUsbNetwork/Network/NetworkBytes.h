#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// Big-endian (network order) field access for the protocol headers. The callers check the bounds first: each function reads or writes
// the bytes from offset on, so a call past the end of the span is a bug in the caller, not a malformed frame.
namespace DemoNetwork {


inline uint16 ReadBe16(std::span<const uint8> bytes, std::size_t offset) {
	return ByteConverter::Get<uint16, ByteOrder::big>(bytes, offset);
}


inline uint32 ReadBe32(std::span<const uint8> bytes, std::size_t offset) {
	return ByteConverter::Get<uint32, ByteOrder::big>(bytes, offset);
}


inline void WriteBe16(std::span<uint8> bytes, std::size_t offset, uint16 value) {
	ByteConverter::Put<uint16, ByteOrder::big>(bytes, offset, value);
}


inline void WriteBe32(std::span<uint8> bytes, std::size_t offset, uint32 value) {
	ByteConverter::Put<uint32, ByteOrder::big>(bytes, offset, value);
}


}
