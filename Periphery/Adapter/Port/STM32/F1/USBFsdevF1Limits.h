#pragma once
#include <Utilities/DataTypes.h>


// The limits of the fsdev block on the STM32F103 (RM0008, USB chapter, section 23). The family of USBDeviceAdapterF1.h and the host
// register model of the F1 tests use these values, so the model and the port agree on them.
//
// The packet memory is 512 bytes, shared with the bxCAN (RM0008 section 23.2). It is read and written as 16-bit halfwords, and each
// halfword sits in the low 16 bits of a 32-bit word, so consecutive halfwords are 4 bytes apart in the CPU address space.
// Section 23.5.2 gives the USB_EPnR registers, and section 23.5.3 the buffer descriptors that point into the packet memory.
struct USBFsdevF1Limits {
	static constexpr uint16 PmaSize = 512;
	static constexpr uint8 PmaElementStride = 4;
	static constexpr uint8 HardwareEndpointCount = 8;
};
