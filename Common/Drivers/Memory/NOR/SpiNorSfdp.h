#pragma once
#include <VHAL.h>
#include <Drivers/Bus/FlashBus/IFlashBus.h>
#include <Drivers/Memory/NOR/SpiNorChip.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// Builds a SpiNorChip from the part's own SFDP table (JESD216B), for a serial NOR part that has one and whose entry is not in the
// build. The part's 9Fh answer gives the ID, and its table (RSFDP, 5Ah) gives the capacity, the page size and the uniform 4 KB erase.
// The caller names the built chip in SpiNor::Config::part, and the driver initializes the part as it does a named one. Identify then
// reports sfdpPresent.
//
// Sources: the Infineon S25FL128L datasheet, Rev. *N (document 002-00124, 2025-09-17), section 10.1 (JESD216B). Table 50 is the SFDP
// header and the parameter headers (printed pages 141 and 142). Table 51 is the basic flash parameter (pages 142 to 148). DWORD 1 (bytes
// 00h to 03h, page 142) gives the uniform 4 KB erase, bits 1:0 = 01b, with opcode 20h in bits 15:8, and the address bytes in bits 18:17,
// where 01b is "3 or 4" and 00b is "3 only". DWORD 2 (bytes 04h to 07h, page 142) is the density in bits, zero based, so the capacity is
// (density + 1) / 8 bytes. DWORD 11 (bytes 28h to 2Bh, page 145) gives the page size: bits 7:4 of its low byte are N, and the page is
// 2^N bytes. The 9Fh answer is section 8.2.1, and its bytes are listed in Table 53 (section 10.2.1). The sector size is the uniform 4 KB
// erase, 4096.
//
// A basic table of 9 DWORDs carries no DWORD 11, so it has no page size. The driver then assumes a 256-byte page. A part with another
// page size in such a table needs its datasheet entry, which the build names in SpiNor::Config::part.
//
// A discovered part has no operation maxima: the erase and program times of its table are not read, so every maximum of its chip is 0.
// The user sets SpiNor::Config::busyTimeoutMs, which bounds each wait.
//
// Results: ok fills the chip. notExist when no part answers 9Fh. notRecognized when the table has no SFDP signature, a major revision
// other than 01h, or no basic parameter header (ID 00h, MSB FFh). notSupported when the table is one the driver does not decode: no
// uniform 4 KB erase with opcode 20h; a capacity above 16 MiB; DWORD 2 bit 31 set (the source prints no encoding for it); address bytes
// 10b or 11b; or a basic table shorter than 9 DWORDs. invalidParameter
// when chipIndex is not on the bus. A refused table does not touch the chip. The decoding of the other cases (the 4-byte instruction
// table, a density above 2 Gbit, and the table's erase and program times) is in #135.
//
// 9Fh is ignored while a program or erase runs (section 8.2.1). Discover does not wait for a busy part, so it is called after power-up,
// or after the part is idle.
//
//   SpiNorChip chip;
//   ResultStatus status = SpiNorSfdp::Discover(bus, 0, chip);
//   SpiNor<Address3>::Config config;
//   config.part = &chip;
//   config.busyTimeoutMs = 100;
//   SpiNor<Address3> flash(bus, config);
class SpiNorSfdp {
private:
	static constexpr uint8 opcodeReadIdentifier = 0x9F;
	static constexpr uint8 opcodeReadSfdp = 0x5A;
	static constexpr uint8 sfdpAddressBytes = 3;
	static constexpr uint8 sfdpDummyClocks = 8;
	static constexpr std::size_t headerBytes = 8;
	static constexpr std::size_t parameterHeaderBytes = 8;
	static constexpr uint32 parameterHeaderOffset = 8;
	static constexpr std::size_t maximumBasicDwords = 16;
	static constexpr std::size_t minimumBasicDwords = 9;
	static constexpr std::size_t pageSizeDword = 11;
	static constexpr uint32 defaultPageBytes = 256;
	static constexpr uint32 addressBytesField3Only = 0x0U;
	static constexpr uint32 addressBytesField3Or4 = 0x1U;
	static constexpr uint8 majorRevision = 0x01;
	static constexpr uint8 basicParameterIdLsb = 0x00;
	static constexpr uint8 basicParameterIdMsb = 0xFF;
	static constexpr uint8 uniformEraseInstruction = 0x20;
	static constexpr uint32 sectorBytes = 4096;
	static constexpr uint64 maximumCapacity = 16u * 1024u * 1024u;


public:
	// Reads the part on chipIndex and fills chip when its table is one the driver decodes. See the header comment for the results.
	static ResultStatus Discover(IFlashBus& bus, uint8 chipIndex, SpiNorChip& chip) {
		if (chipIndex >= bus.ChipCount()) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, 3> identifier{};
		ResultStatus status = ReadIdentifier(bus, chipIndex, identifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsNoPart(identifier)) {
			return ResultStatus::notExist;
		}

		std::array<uint8, headerBytes> header{};
		status = ReadSfdp(bus, chipIndex, 0, header);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (header[0] != 0x53 || header[1] != 0x46 || header[2] != 0x44 || header[3] != 0x50 || header[5] != majorRevision) {
			return ResultStatus::notRecognized;
		}

		uint32 parameterCount = static_cast<uint32>(header[6]) + 1;
		uint32 basicAddress = 0;
		uint32 basicDwords = 0;
		bool found = false;
		for (uint32 index = 0; index < parameterCount && !found; index++) {
			std::array<uint8, parameterHeaderBytes> parameter{};
			status = ReadSfdp(bus, chipIndex, parameterHeaderOffset + index * static_cast<uint32>(parameterHeaderBytes), parameter);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (parameter[0] == basicParameterIdLsb && parameter[7] == basicParameterIdMsb) {
				found = true;
				basicDwords = parameter[3];
				basicAddress = static_cast<uint32>(parameter[4]) | (static_cast<uint32>(parameter[5]) << 8) |
					(static_cast<uint32>(parameter[6]) << 16);
				if (parameter[2] != majorRevision) {
					return ResultStatus::notRecognized;
				}
			}
		}

		if (!found) {
			return ResultStatus::notRecognized;
		}

		if (basicDwords < minimumBasicDwords) {
			return ResultStatus::notSupported;
		}

		if (basicDwords > maximumBasicDwords) {
			basicDwords = static_cast<uint32>(maximumBasicDwords);
		}

		std::array<uint8, maximumBasicDwords * 4> basic{};
		std::span<uint8> basicBytes = std::span<uint8>(basic).first(static_cast<std::size_t>(basicDwords) * 4);
		status = ReadSfdp(bus, chipIndex, basicAddress, basicBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::span<const uint8> table(basic.data(), basicBytes.size());
		uint32 dwordOne = ReadDword(table, 0);
		if ((dwordOne & 0x3U) != 0x1U || ((dwordOne >> 8) & 0xFFU) != uniformEraseInstruction) {
			return ResultStatus::notSupported;
		}

		uint32 addressBytesField = (dwordOne >> 17) & 0x3U;
		if (addressBytesField != addressBytesField3Only && addressBytesField != addressBytesField3Or4) {
			return ResultStatus::notSupported;
		}

		uint32 dwordTwo = ReadDword(table, 4);
		if ((dwordTwo & 0x80000000U) != 0) {
			return ResultStatus::notSupported;
		}

		uint64 capacity = (static_cast<uint64>(dwordTwo) + 1) / 8;
		if (capacity > maximumCapacity) {
			return ResultStatus::notSupported;
		}

		uint32 pageBytes = defaultPageBytes;
		if (basicDwords >= pageSizeDword) {
			uint32 dwordEleven = ReadDword(table, pageSizeDword * 4 - 4);
			pageBytes = 1U << ((dwordEleven >> 4) & 0x0FU);
		}

		chip = SpiNorChip{};
		chip.jedecId = identifier;
		chip.capacity = capacity;
		chip.dieCount = 1;
		chip.pageBytes = pageBytes;
		chip.sectorBytes = sectorBytes;
		chip.sfdp = true;
		return ResultStatus::ok;
	}


private:
	// The 9Fh answer, as SpiNor reads it: a bus read with no address.
	static ResultStatus ReadIdentifier(IFlashBus& bus, uint8 chipIndex, std::array<uint8, 3>& identifier) {
		FlashTransaction transaction;
		transaction.opcode = opcodeReadIdentifier;
		transaction.chip = chipIndex;
		return bus.Read(transaction, std::span<uint8>(identifier));
	}


	// The RSFDP command: a 3-byte address and eight dummy clocks, then the bytes of the table from the address.
	static ResultStatus ReadSfdp(IFlashBus& bus, uint8 chipIndex, uint32 address, std::span<uint8> data) {
		FlashTransaction transaction;
		transaction.opcode = opcodeReadSfdp;
		transaction.address = address;
		transaction.addressBytes = sfdpAddressBytes;
		transaction.dummyCycles = sfdpDummyClocks;
		transaction.chip = chipIndex;
		return bus.Read(transaction, data);
	}


	// A little-endian DWORD at byte offset of the table.
	static uint32 ReadDword(std::span<const uint8> table, std::size_t offset) {
		return static_cast<uint32>(table[offset]) | (static_cast<uint32>(table[offset + 1]) << 8) |
			(static_cast<uint32>(table[offset + 2]) << 16) | (static_cast<uint32>(table[offset + 3]) << 24);
	}


	// All FFh or all 00h: no part answers.
	static bool IsNoPart(const std::array<uint8, 3>& identifier) {
		return (identifier[0] == 0xFF && identifier[1] == 0xFF && identifier[2] == 0xFF) ||
			(identifier[0] == 0x00 && identifier[1] == 0x00 && identifier[2] == 0x00);
	}
};
