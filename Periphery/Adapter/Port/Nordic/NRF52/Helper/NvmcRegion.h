#pragma once
#include <Utilities/DataTypes.h>
#include <cstdint>


// The region rules of the NVMC adapter, with no register in them. The region is the one the BSP gives: a start and an end in device
// addresses, both on a page boundary. Every erase, write and read of the adapter is checked against it before the NVMC is touched, so an
// address below the region, across its end or after it is refused.
//
// The page is the erase unit of the code flash: 4 KB on the nRF52840 (the page size of FICR CODEPAGESIZE is read by the adapter, and
// nrfx_nvmc.c line 71 reads it the same way). The code flash holds FICR CODESIZE pages, counted from address 0 (nrfx_nvmc.c lines 77
// to 92). The user information configuration registers (UICR, 0x10001000) are not code flash, so no region of this class can contain them.
class NvmcRegion {
public:
	// The address that IsInRegion() returns for a page that the flash does not have.
	static constexpr uint32 noPage = 0xFFFFFFFFU;


public:
	// True when the length bytes at address lie inside [regionStart, regionEnd). A zero length is refused, and the end is computed in 64 bits,
	// so an address near the top of the space is not wrapped to a low one.
	static constexpr bool IsInRegion(uint32 regionStart, uint32 regionEnd, uint32 address, uint32 length) {
		if (length == 0U || regionStart >= regionEnd) {
			return false;
		}

		const uint64 lastAddress = static_cast<uint64>(address) + static_cast<uint64>(length);
		return address >= regionStart && lastAddress <= static_cast<uint64>(regionEnd);
	}


	// True when the region is non-empty, both ends lie on a page boundary, and it ends inside the code flash of flashBytes.
	static constexpr bool IsValidRegion(uint32 regionStart, uint32 regionEnd, uint32 pageBytes, uint64 flashBytes) {
		if (pageBytes == 0U || regionStart >= regionEnd) {
			return false;
		}

		if (regionStart % pageBytes != 0U || regionEnd % pageBytes != 0U) {
			return false;
		}

		return static_cast<uint64>(regionEnd) <= flashBytes;
	}


	// The page of an address in the code flash, counted from address 0. noPage for an address at or above the flash size.
	static constexpr uint32 PageOf(uint32 address, uint32 pageBytes, uint64 flashBytes) {
		if (pageBytes == 0U || static_cast<uint64>(address) >= flashBytes) {
			return noPage;
		}

		return address / pageBytes;
	}
};
