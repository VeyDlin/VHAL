#pragma once
#include <Utilities/DataTypes.h>


// The limits of the OTG FS block on the F411 (RM0383 section 22). The F4 family of the adapter (USBDeviceAdapterF4.h) and the family
// of the host tests (SimOtgFsAdapter.h) both take their constants from here, so they cannot drift apart. The host tests check the
// simulator family against this file, and the arm size probe checks the F4 family against it.
struct USBDwc2F4Limits {
	// IN and OUT endpoints of the core, endpoint 0 included (RM0383 section 22.3).
	static constexpr uint8 EndpointCount = 4;
	// Words of dedicated FIFO RAM, 1.25 KB (RM0383 section 22.1).
	static constexpr uint16 FifoWords = 320;
	// Words of the shared receive FIFO, which the port sets at initialization (design section 1.7).
	static constexpr uint16 RxFifoWords = 64;
};
