#pragma once
#include <Adapter/Port/ESP32/Common/USBDwc2ESP.h>
#include <Adapter/Port/ESP32/Common/USBDwc2P4Limits.h>
#include <sdkconfig.h>
#include <esp_err.h>
#include <esp_intr_alloc.h>
#include <esp_private/usb_phy.h>
#include <soc/interrupts.h>
#include <cstdint>


#if !defined(CONFIG_IDF_TARGET_ESP32P4)
	#error "VHAL: the ESP32 USB device adapter is the ESP32-P4 OTG HS core only (USBDeviceAdapterESP.h). Other ESP32 targets have no such core."
#endif


// USB device adapter on the ESP32-P4 OTG HS core (DWC2 4.00a), through the UTMI PHY, at high speed when the parameters set highSpeed and at
// full speed otherwise. The register code is in Common/USBDwc2ESP.h; this file gives the family constants, the register accesses at the
// core's base, and the two things the adapter owns: the PHY (IDF's usb_new_phy(), which also enables the bus clock and the PHY clock and
// resets the core and the PHY) and the interrupt line (esp_intr_alloc() of ETS_USB_OTG_INTR_SOURCE). The shared USB stack
// (Common/Protocols/USB) runs on this adapter unchanged.
//
// The interrupt has no ESP_INTR_FLAG_IRAM in this version: the core's handler calls the user's callbacks (the device stack's events),
// which are in flash, so an IRAM handler would need every callee in IRAM as well. The packet sizes follow the enumerated speed, and the
// FIFO layout is the same at both speeds.


// The family of the OTG HS core on the P4: the constants of USBDwc2P4Limits.h, the register and FIFO accesses at the core's address,
// and the clock as the PHY handle reads it.
struct USBDwc2FamilyP4 {
	static constexpr uint8 EndpointCount = USBDwc2P4Limits::EndpointCount;
	static constexpr uint16 FifoWords = USBDwc2P4Limits::FifoWords;
	static constexpr uint16 RxFifoWords = USBDwc2P4Limits::RxFifoWords;
	// Slave mode: the CPU moves every packet through the FIFO (USBDwc2ESP.h). The buffer DMA family (USBDeviceAdapterBufferDmaESP.h) changes this.
	static constexpr bool BufferDma = false;
	// The core's base. DR_REG_USB2_BASE is DR_REG_HPPERIPH0_BASE + 0 = 0x50000000 (IDF components/soc/esp32p4/register/hw_ver1/soc/reg_base.h:9,
	// :39), and USB_DWC_HS is the same address in esp32p4.peripherals.ld:117. The address is used here, because reg_base.h is not
	// included by the device adapter's headers.
	static constexpr uintptr_t RegisterBase = 0x50000000U;
	// The PHY that the adapter holds. It is the family's, so IsClockEnabled() reads the same state as the adapter does.
	static inline usb_phy_handle_t phyHandle = nullptr;


	// The core's clock is on while the PHY is up: usb_new_phy() enables the bus clock and the PHY reference clock (IDF
	// components/hal/esp32p4/include/hal/usb_utmi_ll.h:42-48), and usb_del_phy() turns them off.
	static bool IsClockEnabled() {
		return phyHandle != nullptr;
	}


	// Nothing to do here. IDF resets the core and the PHY inside usb_new_phy(), so the adapter does not pulse a reset of its own. The
	// adapter's ReleasePeripheral() deletes the PHY at deinitialization.
	static void ResetPeripheral() {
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


// The device adapter over a family. The family is a parameter so that the host tests (SimDwc2P4Adapter.h) run this same class on the
// register model; the real adapter is AUSB, below.
template<typename Family>
class USBDeviceAdapterESP : public USBDwc2ESP<Family> {
private:
	// The interrupt of the core, from esp_intr_alloc(). Held from the first initialization until the deinitialization.
	intr_handle_t interruptHandle = nullptr;


public:
	USBDeviceAdapterESP() : USBDwc2ESP<Family>(Family::RegisterBase) {
	}


	~USBDeviceAdapterESP() {
		if (this->peripheryState == IAdapter::PeripheryState::initialized) {
			this->Deinitialization();
		}
	}


protected:
	// Brings the PHY up, allocates the interrupt disabled, runs the core's initialization, and enables the interrupt last. What this call
	// acquired is released again when a step fails, so a failed call leaves nothing held.
	virtual ResultStatus Initialization() override {
		const bool phyWasHeld = Family::phyHandle != nullptr;
		const bool interruptWasHeld = interruptHandle != nullptr;
		ResultStatus status = AcquirePhy();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = AllocateInterrupt();
		if (status == ResultStatus::ok) {
			status = USBDwc2ESP<Family>::Initialization();
		}

		if (status == ResultStatus::ok && esp_intr_enable(interruptHandle) != ESP_OK) {
			status = ResultStatus::unknownError;
		}

		if (status != ResultStatus::ok) {
			if (!interruptWasHeld) {
				ReleaseInterrupt();
			}

			if (!phyWasHeld) {
				ReleasePhy();
			}
		}

		return status;
	}


	// The adapter's part of the deinitialization: the interrupt is freed first, then the PHY is deleted. The core has disconnected by now.
	virtual ResultStatus ReleasePeripheral() override {
		const ResultStatus status = ReleaseInterrupt();
		if (status != ResultStatus::ok) {
			return status;
		}

		return ReleasePhy();
	}


private:
	// The PHY of the core: UTMI, device mode, and the HS PHY speed, which is the only speed UTMI accepts (IDF components/usb/usb_phy.c:197).
	// The core's speed is its DCFG.DSPD (high speed when the parameters set highSpeed), not this speed.
	ResultStatus AcquirePhy() {
		if (Family::phyHandle != nullptr) {
			return ResultStatus::ok;
		}

		usb_phy_config_t config = {};
		config.controller = USB_PHY_CTRL_OTG;
		config.target = USB_PHY_TARGET_UTMI;
		config.otg_mode = USB_OTG_MODE_DEVICE;
		config.otg_speed = USB_PHY_SPEED_HIGH;
		if (usb_new_phy(&config, &Family::phyHandle) != ESP_OK) {
			return ResultStatus::notReady;
		}

		return ResultStatus::ok;
	}


	ResultStatus ReleasePhy() {
		if (Family::phyHandle == nullptr) {
			return ResultStatus::ok;
		}

		if (usb_del_phy(Family::phyHandle) != ESP_OK) {
			return ResultStatus::unknownError;
		}

		Family::phyHandle = nullptr;
		return ResultStatus::ok;
	}


	// The interrupt is allocated disabled, so the handler cannot run before the core is initialized. Initialization() enables it last.
	ResultStatus AllocateInterrupt() {
		if (interruptHandle != nullptr) {
			return ResultStatus::ok;
		}

		if (esp_intr_alloc(ETS_USB_OTG_INTR_SOURCE, ESP_INTR_FLAG_INTRDISABLED, &USBDeviceAdapterESP::InterruptTrampoline, this, &interruptHandle) != ESP_OK) {
			return ResultStatus::notReady;
		}

		return ResultStatus::ok;
	}


	ResultStatus ReleaseInterrupt() {
		if (interruptHandle == nullptr) {
			return ResultStatus::ok;
		}

		if (esp_intr_free(interruptHandle) != ESP_OK) {
			return ResultStatus::unknownError;
		}

		interruptHandle = nullptr;
		return ResultStatus::ok;
	}


	// The handler the interrupt runs: the instance it was allocated for serves the core.
	static void InterruptTrampoline(void* context) {
		static_cast<USBDeviceAdapterESP*>(context)->IrqHandler();
	}
};


// The adapter of the ESP32-P4 OTG HS core, as the application declares it.
using AUSB = USBDeviceAdapterESP<USBDwc2FamilyP4>;
