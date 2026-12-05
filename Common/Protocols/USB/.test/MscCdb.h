#pragma once
#include <VHAL.h>
#include <Utilities/Data/ByteConverter.h>
#include <array>


// The 10-byte command descriptor block of READ(10), WRITE(10) and VERIFY(10): the opcode, the block address in bytes 2 to 5 and the
// transfer length in blocks in bytes 7 and 8. Both numbers are big endian. The mass storage tests share this block builder.
constexpr std::array<uint8, 10> Cdb10(uint8 opcode, uint32 lba, uint16 count) {
	std::array<uint8, 10> cdb{};
	cdb[0] = opcode;
	ByteConverter::Put<uint32, ByteOrder::big>(cdb, 2, lba);
	ByteConverter::Put<uint16, ByteOrder::big>(cdb, 7, count);
	return cdb;
}
