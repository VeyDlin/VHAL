#pragma once


// The 512-byte SRAM of the STM32F103 is the packet memory of the USB (RM0008 section 23.2) and the mailboxes and filters of the bxCAN
// (RM0008 section 24). Only one of them can run in it. The USB refuses to start while the CAN1 clock is on (USBFsdevF1.h,
// Initialization()), and the CAN refuses to start while the USB clock is on (CANAdapterF1.h, Initialization()). Both sides read the
// clock bits in RCC->APB1ENR through this header, so the rule is written in one place. It compiles only where both peripherals exist.
#if defined(USB) && defined(CAN1)

struct SharedSramF1 {
	// True while the USB peripheral clock is on, which is the USB owning the shared SRAM.
	static bool UsbClockEnabled() {
		return (RCC->APB1ENR & RCC_APB1ENR_USBEN) != 0;
	}


	// True while the CAN1 clock is on, which is the bxCAN owning the shared SRAM.
	static bool CanClockEnabled() {
		return (RCC->APB1ENR & RCC_APB1ENR_CAN1EN) != 0;
	}
};

#endif
