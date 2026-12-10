#pragma once
#include <Utilities/DataTypes.h>


// The limits of the OTG HS core of the ESP32-P4 (DWC2 4.00a, GSNPSID 0x4F54400A, read on the chip). The family of the device adapter
// (USBDeviceAdapterESP.h) and the family of the host tests (SimDwc2P4Adapter.h) take their constants from here, so they cannot drift
// apart. The host tests check the register model against this file.
struct USBDwc2P4Limits {
	// IN and OUT endpoints the port may open, endpoint 0 included, one count for both directions as on the F4. The core has IN
	// endpoints 0 to 7 (GHWCFG4.ineps = 7, the field counts from 0). OUT endpoints 8 to 15 exist in the core but this version does not use
	// them: the port refuses to open them, and the TX FIFO registers exist for the IN endpoints only.
	static constexpr uint8 EndpointCount = 8;
	// Words of dedicated FIFO RAM: GHWCFG3.dfifodepth = 896, read on the chip. GDFIFOCFG.epinfobaseaddr = 896 agrees, and the 128
	// words above it hold the endpoint information (GDFIFOCFG.gdfifocfg = 1024).
	static constexpr uint16 FifoWords = 896;
	// Words of the shared receive FIFO, set at initialization. This value is the adapter's choice, not a register reading, and it is the
	// same at both speeds, so the full-speed layout does not move. One 512-byte packet needs 512 / 4 + 2 = 130 words at least (IDF
	// components/hal/usb_dwc_hal.c:243, "Two lines are reserved for status quadlets"), and 256 words hold one of them with room to spare. Two
	// 512-byte packets with their status words need 258 words, so the second one waits in the endpoint until the first is popped. The core
	// NAKs a packet that does not fit (TRM 44.4.6.2, the device OUT transaction), so it is sent again and no data is lost.
	static constexpr uint16 RxFifoWords = 256;
};
