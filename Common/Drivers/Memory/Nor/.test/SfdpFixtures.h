#pragma once
#include "SimSpiNor.h"
#include <array>
#include <cstddef>
#include <vector>


// The SFDP space of the Infineon S25FL128L, every byte from the datasheet "128 Mb (16 MB)/256 Mb (32 MB) FL-L flash, SPI multi-I/O,
// 3.0 V", Rev. *N (document 002-00124, 2025-09-17), section 10.1 (JESD216B). Each byte is cited by its table and printed page. The
// header is Table 50 (printed pages 141 and 142). The basic parameter table is Table 51 (printed pages 142 to 148), and it sits at
// byte address 0300h, the pointer of its parameter header. The bytes the datasheet does not print are FFh, the undefined space.
// The 4-byte address parameter at 0340h is not printed in the sourced pages, so it is FFh here; the driver does not read it.
//
// Table 51 prints the byte values of each DWORD in its data column. Where the hex line of a DWORD does not match that column, the
// column is used: the printed DWORD 11 hex line reads 29_74_81, and its binary and nibble lines give 29_E4_81 (byte 29h is E4h), and
// the printed DWORD 16 hex line reads A1_F8_60_E8, and its data column, nibble line and binary line give byte 3Dh as 50h.


namespace S25Fl128lSource {


constexpr std::size_t headerBytes = 24;
constexpr std::size_t basicParameterOffset = 0x300;
constexpr std::size_t basicParameterBytes = 64;


// Table 50, bytes 00h to 17h, pages 141 and 142: the signature SFDP (00h to 03h, 53h 46h 44h 50h), the minor revision 06h (04h), the
// major revision 01h (05h), the number of parameter headers minus one, 01h (06h), and FFh (07h). The first parameter header is
// 08h to 0Fh: ID LSB 00h (08h), minor 06h (09h), major 01h (0Ah), length 10h DWORDs (0Bh), pointer 000300h (0Ch to 0Eh), and ID MSB FFh
// (0Fh). The second is 10h to 17h: ID LSB 84h, the 4-byte address parameter, pointer 000340h, and length 2 DWORDs.
constexpr std::array<uint8, headerBytes> header = {
	0x53, 0x46, 0x44, 0x50, 0x06, 0x01, 0x01, 0xFF,
	0x00, 0x06, 0x01, 0x10, 0x00, 0x03, 0x00, 0xFF,
	0x84, 0x00, 0x01, 0x02, 0x40, 0x03, 0x00, 0xFF
};


// Table 51, the basic parameter table, DWORD 1 to DWORD 16, in byte order from 00h (relative to 0300h).
constexpr std::array<uint8, basicParameterBytes> basicParameter = {
	// DWORD 1, bytes 00h to 03h, page 142: E5h, 20h, FBh, FFh. Bits 1:0 = 01b (uniform 4 KB), bits 15:8 = 20h, bits 18:17 = 01b.
	0xE5, 0x20, 0xFB, 0xFF,
	// DWORD 2, bytes 04h to 07h, page 142: FFh, FFh, FFh, 07h. The density is 07FFFFFFh, 128 Mb, in bits, zero based.
	0xFF, 0xFF, 0xFF, 0x07,
	// DWORD 3, bytes 08h to 0Bh, page 143: 48h, EBh, 08h, 6Bh.
	0x48, 0xEB, 0x08, 0x6B,
	// DWORD 4, bytes 0Ch to 0Fh, page 143: 08h, 3Bh, 88h, BBh.
	0x08, 0x3B, 0x88, 0xBB,
	// DWORD 5, bytes 10h to 13h, page 143: FEh, FFh, FFh, FFh.
	0xFE, 0xFF, 0xFF, 0xFF,
	// DWORD 6, bytes 14h to 17h, page 143: FFh, FFh, FFh, FFh.
	0xFF, 0xFF, 0xFF, 0xFF,
	// DWORD 7, bytes 18h to 1Bh, pages 143 and 144: FFh, FFh, 48h, EBh.
	0xFF, 0xFF, 0x48, 0xEB,
	// DWORD 8, bytes 1Ch to 1Fh, page 144: 0Ch (4 KB sector type 1, 2^12 bytes), 20h (instruction), 0Fh (32 KB), 52h (instruction).
	0x0C, 0x20, 0x0F, 0x52,
	// DWORD 9, bytes 20h to 23h, page 144: 10h (64 KB), D8h, 00h (sector type 4 not supported), FFh.
	0x10, 0xD8, 0x00, 0xFF,
	// DWORD 10, bytes 24h to 27h, page 144: 21h, 5Ah, C1h, FEh. The hex line of the page reads FE_C1_5A_21, the same bytes.
	0x21, 0x5A, 0xC1, 0xFE,
	// DWORD 11, bytes 28h to 2Bh, page 145: 81h, E4h, 29h, D1h. Byte 28h bits 7:4 = 1000b, page size 2^8 = 256 bytes. Byte 2Bh is the
	// chip erase field for 128 Mb (D1h).
	0x81, 0xE4, 0x29, 0xD1,
	// DWORD 12, bytes 2Ch to 2Fh, pages 145 and 146: CCh, 83h, 18h, 44h.
	0xCC, 0x83, 0x18, 0x44,
	// DWORD 13, bytes 30h to 33h, page 146: 7Ah, 75h, 7Ah, 75h.
	0x7A, 0x75, 0x7A, 0x75,
	// DWORD 14, bytes 34h to 37h, pages 146 and 147: F7h, A2h, D5h, 5Ch.
	0xF7, 0xA2, 0xD5, 0x5C,
	// DWORD 15, bytes 38h to 3Bh, pages 147 and 148: 22h, F6h, 5Dh, FFh.
	0x22, 0xF6, 0x5D, 0xFF,
	// DWORD 16, bytes 3Ch to 3Fh, page 148: E8h, 50h, F8h, A1h.
	0xE8, 0x50, 0xF8, 0xA1
};


}


// The SFDP space of the S25FL128L: the header at 0 and the basic parameter table at 0300h, with FFh in the undefined space.
inline std::vector<uint8> S25Fl128lSfdpSpace() {
	std::vector<uint8> space(S25Fl128lSource::basicParameterOffset + S25Fl128lSource::basicParameterBytes, static_cast<uint8>(0xFF));

	for (std::size_t index = 0; index < S25Fl128lSource::headerBytes; index++) {
		space[index] = S25Fl128lSource::header[index];
	}

	for (std::size_t index = 0; index < S25Fl128lSource::basicParameterBytes; index++) {
		space[S25Fl128lSource::basicParameterOffset + index] = S25Fl128lSource::basicParameter[index];
	}

	return space;
}


// The S25FL128L as a fixture, with the given SFDP space. 9Fh gives 01h, 60h and 18h (section 8.2.1 and Table 53, section 10.2.1,
// printed page 150: manufacturer 01h, memory type 60h, density 18h for 128 Mb). ABh gives 18h (section 8.12.2: the device ID of the
// family is listed in Table 53). The array is 16 MiB.
inline SimNorFixture S25Fl128lFixture(const std::vector<uint8>& space) {
	SimNorFixture fixture;
	fixture.capacity = 16u * 1024u * 1024u;
	fixture.jedecId = std::array<uint8, 3>{ 0x01, 0x60, 0x18 };
	fixture.deviceId = 0x18;
	fixture.timing = SimNorTiming::Typical();
	fixture.sfdp = space;
	return fixture;
}


namespace W25Q128NineDwordSource {


// The SFDP space of a W25Q128 part, read from the real part through SFDP (RSFDP, 5Ah) on 2026-12-13. Only the bytes that were read are
// listed; every other byte of the space is FFh. The table is JESD216 minor revision 00h with 9 DWORDs and no DWORD 11, so it has no page
// size. The 9Fh answer of this part is EFh, 40h, 18h.
//
// The header is 00h to 0Fh: the signature SFDP (53h 46h 44h 50h), the minor revision 00h (04h), the major revision 01h (05h), one
// number of parameter headers minus one, 00h (06h), and 0FFh (07h). The basic parameter header is 08h to 0Fh: ID LSB 00h, minor 00h, major
// 01h, length 09h DWORDs (0Bh), pointer 000080h (0Ch to 0Eh), and ID MSB FFh (0Fh).
constexpr std::size_t headerBytes = 16;
constexpr std::size_t basicParameterOffset = 0x80;
constexpr std::size_t basicParameterBytes = 36;
constexpr std::size_t spaceBytes = basicParameterOffset + basicParameterBytes;


constexpr std::array<uint8, headerBytes> header = {
	0x53, 0x46, 0x44, 0x50, 0x00, 0x01, 0x00, 0xFF,
	0x00, 0x00, 0x01, 0x09, 0x80, 0x00, 0x00, 0xFF
};


// The basic parameter table at 0080h, DWORD 1 to DWORD 9, in byte order. DWORD 1 is E5h, 20h, F1h, FFh: bits 1:0 = 01b (uniform 4 KB),
// bits 15:8 = 20h, bits 18:17 = 00b (3-byte addressing only). DWORD 2 is FFh, FFh, FFh, 07h: a 128 Mbit density, zero based.
constexpr std::array<uint8, basicParameterBytes> basicParameter = {
	0xE5, 0x20, 0xF1, 0xFF,
	0xFF, 0xFF, 0xFF, 0x07,
	0x44, 0xEB, 0x08, 0x6B,
	0x08, 0x3B, 0x42, 0xBB,
	0xFE, 0xFF, 0xFF, 0xFF,
	0xFF, 0xFF, 0x00, 0x00,
	0xFF, 0xFF, 0x21, 0xEB,
	0x0C, 0x20, 0x0F, 0x52,
	0x10, 0xD8, 0x00, 0x00
};


}


// The SFDP space of the W25Q128 with a 9-DWORD JESD216 table: the header at 0, the basic table at 0080h, and FFh everywhere else.
inline std::vector<uint8> W25Q128NineDwordSfdpSpace() {
	std::vector<uint8> space(W25Q128NineDwordSource::spaceBytes, static_cast<uint8>(0xFF));

	for (std::size_t index = 0; index < W25Q128NineDwordSource::headerBytes; index++) {
		space[index] = W25Q128NineDwordSource::header[index];
	}

	for (std::size_t index = 0; index < W25Q128NineDwordSource::basicParameterBytes; index++) {
		space[W25Q128NineDwordSource::basicParameterOffset + index] = W25Q128NineDwordSource::basicParameter[index];
	}

	return space;
}


// The W25Q128 as a fixture with the 9-DWORD space: 9Fh gives EFh, 40h, 18h, and the array is 16 MiB.
inline SimNorFixture W25Q128NineDwordFixture(const std::vector<uint8>& space) {
	SimNorFixture fixture;
	fixture.capacity = 16u * 1024u * 1024u;
	fixture.jedecId = std::array<uint8, 3>{ 0xEF, 0x40, 0x18 };
	fixture.deviceId = 0x18;
	fixture.timing = SimNorTiming::Typical();
	fixture.sfdp = space;
	return fixture;
}
