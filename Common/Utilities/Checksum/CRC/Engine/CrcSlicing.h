#pragma once
#include <Utilities/Checksum/CRC/CrcParameters.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>

namespace Checksum {


// The reflected polynomial of the parameters, in the low width bits of a 32-bit register.
template<CrcParameters Parameters>
constexpr uint32 CrcSlicingPolynomial() {
	return static_cast<uint32>(CrcReverse(Parameters.polynomial, Parameters.width));
}


// The eight tables of the slicing engine. Entry i of table k is the register after the byte i and then k zero bytes, the register starting
// at i. Table 0 is the byte table; each later table is one byte further, built from the one before it.
//
// The register is 32 bits for every width. A reflected register of width bits never has a bit at or above the width: the polynomial has
// none, and a right shift brings in zero. So the 32-bit register gives the same bits as the register of the width, for any width up to 32,
// and the tables need no narrower type.
template<CrcParameters Parameters>
constexpr std::array<std::array<uint32, 256>, 8> CrcMakeSlicingTables() {
	constexpr uint32 polynomial = CrcSlicingPolynomial<Parameters>();
	std::array<std::array<uint32, 256>, 8> tables{};
	for (std::size_t index = 0; index < 256; index++) {
		uint32 remainder = static_cast<uint32>(index);
		for (uint8 step = 0; step < 8; step++) {
			const bool feedback = (remainder & 1) != 0;
			remainder >>= 1;
			if (feedback) {
				remainder ^= polynomial;
			}
		}

		tables[0][index] = remainder;
	}

	for (std::size_t table = 1; table < 8; table++) {
		for (std::size_t index = 0; index < 256; index++) {
			const uint32 previous = tables[table - 1][index];
			tables[table][index] = (previous >> 8) ^ tables[0][previous & 0xFFu];
		}
	}

	return tables;
}


// The tables of one parameter set, as flash data: each algorithm stores its own 8 KB, and a parameter set that is not used stores none.
template<CrcParameters Parameters>
struct CrcSlicingTablesOf {
	static constexpr std::array<std::array<uint32, 256>, 8> tables = CrcMakeSlicingTables<Parameters>();
};


// The four bytes at offset, least significant first, as a 32-bit word. Each byte is read on its own, so the span may start at any address.
constexpr uint32 CrcSlicingWord(std::span<const uint8> data, std::size_t offset) {
	return static_cast<uint32>(data[offset])
		| (static_cast<uint32>(data[offset + 1]) << 8)
		| (static_cast<uint32>(data[offset + 2]) << 16)
		| (static_cast<uint32>(data[offset + 3]) << 24);
}


// The slicing-by-8 engine: a reflected CRC of 1 to 32 bits, eight bytes per step, with eight 256-entry tables of 32 bits (8 KB) for each
// algorithm. A step XORs the first four bytes into the register and looks each of the eight bytes up in its own table. The bytes that do
// not fill a step go one at a time through the byte table, so any length works and the span may start at any address. The step takes eight
// bytes where the table engine takes one, and its eight tables are the price.
//
// It takes reflected CRCs only: the tables are built on the reflected register. A normal input or a normal output is refused by Supports,
// so the Crc type says the engine cannot compute the CRC.
struct CrcSlicing {
	template<CrcParameters Parameters>
	static constexpr bool Supports() {
		return Parameters.reflectIn && Parameters.reflectOut && Parameters.width >= 1 && Parameters.width <= 32;
	}


	template<CrcParameters Parameters>
	static constexpr CrcRegister<Parameters.width> Run(CrcRegister<Parameters.width> start, std::span<const uint8> data) {
		static_assert(Parameters.reflectIn && Parameters.reflectOut && Parameters.width >= 1 && Parameters.width <= 32,
			"CRC slicing: the engine takes reflected CRCs of 1 to 32 bits: refin and refout must both be set");
		const std::array<std::array<uint32, 256>, 8>& tables = CrcSlicingTablesOf<Parameters>::tables;
		uint32 remainder = start;
		std::size_t index = 0;
		for (; index + 8 <= data.size(); index += 8) {
			const uint32 word = remainder ^ CrcSlicingWord(data, index);
			remainder = tables[7][word & 0xFFu]
				^ tables[6][(word >> 8) & 0xFFu]
				^ tables[5][(word >> 16) & 0xFFu]
				^ tables[4][word >> 24]
				^ tables[3][data[index + 4]]
				^ tables[2][data[index + 5]]
				^ tables[1][data[index + 6]]
				^ tables[0][data[index + 7]];
		}

		for (; index < data.size(); index++) {
			remainder = (remainder >> 8) ^ tables[0][(remainder ^ data[index]) & 0xFFu];
		}

		return remainder;
	}
};
}
