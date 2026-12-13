#pragma once
#include <Adapter/Port/STM32/Common/UsbDwc2.h>
#include <Adapter/Port/STM32/F4/UsbDwc2F4Limits.h>


// USB device adapter on the STM32F411 OTG FS block (DWC2). The register code is in Port/STM32/Common/UsbDwc2.h; this file gives the
// family constants and the register accesses.
//
// The application's BSP must provide the 48 MHz USB clock (PLL48CK from PLLQ), enable the OTG FS clock (RCC_AHB2ENR.OTGFSEN), and
// set the PA11 and PA12 pins to alternate function 10. The OTG_FS_IRQn priority is set by the BSP as well. Without the peripheral
// clock, Initialization() returns notReady.


// The family constants of the OTG FS block on the F411 (UsbDwc2F4Limits.h), and the register accesses through the CMSIS addresses.
struct UsbDwc2FamilyF4 {
	static constexpr uint8 EndpointCount = UsbDwc2F4Limits::EndpointCount;
	static constexpr uint16 FifoWords = UsbDwc2F4Limits::FifoWords;
	static constexpr uint16 RxFifoWords = UsbDwc2F4Limits::RxFifoWords;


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


using AUsb = class UsbDeviceAdapterF4;


class UsbDeviceAdapterF4 : public UsbDwc2<UsbDwc2FamilyF4> {
public:
	UsbDeviceAdapterF4(USB_OTG_GlobalTypeDef* handle = USB_OTG_FS)
		: UsbDwc2(reinterpret_cast<uintptr_t>(handle)) {
	}


	~UsbDeviceAdapterF4() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}
};
