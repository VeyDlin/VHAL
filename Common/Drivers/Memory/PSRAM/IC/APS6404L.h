#pragma once
#include <Drivers/Memory/PSRAM/SpiPsramChip.h>


// The AP Memory APS6404L: 64 Mbit, 8 MiB, serial PSRAM. The same die is sold as Espressif's ESP-PSRAM64H (3.3 V, 133 MHz) and
// Lyontek's LY68L6400. The identification bytes are from the Espressif ESP-PSRAM64/64H datasheet, 6.4 Figure 6-7 (0D 5D then the
// EID) and the AP Memory APS6404L-SQR datasheet, 12.1 Figure 13; the density code 0b010 is the 64 Mbit code. The geometry and
// times are from the two datasheets: 1 KiB pages (AP 9.2, ESP 5.2), the 150 us power-up (AP 8, ESP 3), the 50 ns reset (AP 16.6),
// the 133 MHz maximum (ESP 1) and the 33 MHz Read ID limit (AP 9.5, the stricter source). Source record: the PSRAM track's
// sources.md.


namespace SpiPsramIC {


inline constexpr SpiPsramChip APS6404L{
	.manufacturer = 0x0D,
	.kgdPass = 0x5D,
	.densityMask = 0xE0,
	.densityCode = 0x40,
	.capacity = 8u * 1024u * 1024u,
	.pageBytes = 1024,
	.maxClockHz = 133'000'000,
	.readIdMaxClockHz = 33'000'000,
	.powerUpUs = 150,
	.resetUs = 1
};


}
