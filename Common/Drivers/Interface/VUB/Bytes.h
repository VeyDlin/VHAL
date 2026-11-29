#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Data/ByteConverter.h>
#include <cstddef>

namespace VUB {


// The longest timeout in milliseconds. The deadlines are signed 32-bit counts of microseconds, so a timeout above this would wrap.
inline constexpr uint32 MaxTimeoutMs = 2147483;


// The step of the session numbers: the first number of a session is the boot value times this odd factor, so boot values that follow each
// other give first numbers far apart. Each layer keeps its own width and its own use of the value (see RequesterOf::SetSession and
// ReliableWire::FirstOf).
inline constexpr uint32 SessionStep = 0x9E37;


// The step of the session tags: the mixed byte of a boot value is bits 8 to 15 of the boot value times this odd factor. It is not
// SessionStep: with the same factor the mixed byte would be the high byte of the first number, and the boot values that share a tag would
// have first numbers within 256 of each other. Boot values that follow each other give mixed bytes 0x5B or 0x5C apart (see ReliableWire::MixOf).
inline constexpr uint32 TagStep = 0x5B37;


// Little-endian field helpers for header and length fields: thin adapters over ByteConverter. They read and write at a byte pointer, so the
// caller checks the bounds.
inline void PutLe16(uint8* at, uint16 value) {
	ByteConverter::Put<uint16, ByteOrder::little>(at, 0, value);
}


inline uint16 GetLe16(const uint8* at) {
	return ByteConverter::Get<uint16, ByteOrder::little>(at, 0);
}


inline void PutLe32(uint8* at, uint32 value) {
	ByteConverter::Put<uint32, ByteOrder::little>(at, 0, value);
}


inline uint32 GetLe32(const uint8* at) {
	return ByteConverter::Get<uint32, ByteOrder::little>(at, 0);
}

}
