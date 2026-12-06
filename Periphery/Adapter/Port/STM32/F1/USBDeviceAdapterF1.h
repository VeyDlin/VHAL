#pragma once
#include <Adapter/Port/STM32/F1/USBFsdevF1.h>
#include <Adapter/Port/STM32/F1/USBFsdevF1Limits.h>


// USB device adapter on the STM32F103 full-speed USB peripheral, "fsdev". The register code is in Port/STM32/F1/USBFsdevF1.h; this
// file gives the family constants and the two checks the F1 needs.
//
// The application's BSP must provide a 48 MHz clock to the USB peripheral (RCC_CFGR USBPRE, RM0008 section 7.3.2), enable the USB
// peripheral clock (RCC_APB1ENR USBEN), and set the USB_LP_CAN1_RX0_IRQn priority. The BSP code is on the USB adapter wiki page.
// Without the peripheral clock, Initialization() returns notReady. While the CAN1 clock is on, it returns busy, because the CAN and
// the USB share the packet memory.
//
// IrqHandler() serves every flag of the controller. The application calls it from the USB_LP_CAN1_RX0_IRQn vector only: USB_HP_CAN1_TX_IRQn
// must stay disabled, or the same flags would be served from two vectors.


// The family constants of the fsdev block on STM32F103. The packet memory, the endpoint count and the clock bits are the ones of the
// F1 (USBFsdevF1Limits.h and RM0008 section 23); the clock and the shared-memory check read the RCC of the part.
struct USBFsdevFamilyF1 {
	// Packet memory (512 bytes at USB_PMAADDR), accessed as 16-bit halfwords on a 32-bit stride.
	static constexpr uintptr_t PmaBase = USB_PMAADDR;
	static constexpr uint16 PmaSize = USBFsdevF1Limits::PmaSize;
	static constexpr uint8 PmaElementStride = USBFsdevF1Limits::PmaElementStride;
	static constexpr uint8 HardwareEndpointCount = USBFsdevF1Limits::HardwareEndpointCount;


	static bool IsClockEnabled() {
		return (RCC->APB1ENR & RCC_APB1ENR_USBEN) != 0;
	}


	// Pulses the USB reset bit of APB1RSTR, which clears the peripheral's registers. The clock bit is not touched.
	static void ResetPeripheral() {
		RCC->APB1RSTR |= RCC_APB1RSTR_USBRST;
		RCC->APB1RSTR &= ~RCC_APB1RSTR_USBRST;
	}


	// The bxCAN uses the same packet memory and cannot run with the USB (RM0008 section 23.2). Its clock is the only signal the port
	// has, and the CAN adapter's wiki says the BSP stops the controller before it switches the clock off.
	static bool IsSharedSramInUse() {
		return (RCC->APB1ENR & RCC_APB1ENR_CAN1EN) != 0;
	}
};


using AUSB = class USBDeviceAdapterF1;


class USBDeviceAdapterF1 : public USBFsdev<USBFsdevFamilyF1> {
public:
	USBDeviceAdapterF1(USB_TypeDef* handle = USB)
		: USBFsdev(reinterpret_cast<uintptr_t>(handle)) {
	}
};
