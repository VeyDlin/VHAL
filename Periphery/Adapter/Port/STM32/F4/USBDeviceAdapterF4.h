#pragma once
#include <Adapter/Port/STM32/Common/USBDwc2.h>
#include <Adapter/Port/STM32/F4/USBDwc2F4Limits.h>


// USB device adapter on the STM32F411 OTG FS block (DWC2). The register code is in Port/STM32/Common/USBDwc2.h; this file gives the
// family constants and the register accesses.
//
// The application's BSP must provide the 48 MHz USB clock (PLL48CK from PLLQ), enable the OTG FS clock (RCC_AHB2ENR.OTGFSEN), and
// set the PA11 and PA12 pins to alternate function 10. The OTG_FS_IRQn priority is set by the BSP as well. Without the peripheral
// clock, Initialization() returns notReady.


// The family constants of the OTG FS block on the F411 (USBDwc2F4Limits.h), and the register accesses through the CMSIS addresses.
struct USBDwc2FamilyF4 {
	static constexpr uint8 EndpointCount = USBDwc2F4Limits::EndpointCount;
	static constexpr uint16 FifoWords = USBDwc2F4Limits::FifoWords;
	static constexpr uint16 RxFifoWords = USBDwc2F4Limits::RxFifoWords;


	static bool IsClockEnabled() {
		return (RCC->AHB2ENR & RCC_AHB2ENR_OTGFSEN) != 0;
	}


	// Pulses the OTG FS reset bit of AHB2, which resets this instance only.
	static void ResetPeripheral() {
		RCC->AHB2RSTR |= RCC_AHB2RSTR_OTGFSRST;
		RCC->AHB2RSTR &= ~RCC_AHB2RSTR_OTGFSRST;
	}


	static uint32 ReadRegister(uintptr_t address) {
		return *reinterpret_cast<volatile uint32*>(address);
	}


	static void WriteRegister(uintptr_t address, uint32 value) {
		*reinterpret_cast<volatile uint32*>(address) = value;
	}


	static uint32 ReadFifo(uintptr_t address) {
		return *reinterpret_cast<volatile uint32*>(address);
	}


	static void WriteFifo(uintptr_t address, uint32 value) {
		*reinterpret_cast<volatile uint32*>(address) = value;
	}
};


using AUSB = class USBDeviceAdapterF4;


class USBDeviceAdapterF4 : public USBDwc2<USBDwc2FamilyF4> {
public:
	USBDeviceAdapterF4(USB_OTG_GlobalTypeDef* handle = USB_OTG_FS)
		: USBDwc2(reinterpret_cast<uintptr_t>(handle)) {
	}


	~USBDeviceAdapterF4() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}
};
