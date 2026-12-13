#pragma once
#include <Adapter/PowerAdapter.h>
#include <nrf52/nrf52_erratas.h>
#include <cstdint>

using APower = class PowerAdapterNRF52;


// Power of the nRF52840: the reset reason (POWER RESETREAS), the power-fail comparator (POWER POFCON and the POFWARN event), the sleep
// (System ON, WFI) and System OFF. The port does not touch CLOCK: HFCLK is started by System::InitPlatform, and LFCLK is not used here.
//
// Modes (ModeOption), in the order of the contract's depth. Sleep is System ON: the core stops in WFI and any enabled interrupt wakes it,
// and EnterLowPower() returns. Stop is not on the nRF52840 (no mode between sleep and System OFF), so it is refused with invalidParameter.
// Shutdown is System OFF: the RAM is lost, and the wakeup is a reset, so EnterLowPower() does not return. The reset cause of the wakeup
// is LowPowerWakeup, and GetWakeupPin() tells which pin woke the chip.
//
// Wakeup pins. The nRF52840 has no dedicated wakeup inputs; a GPIO wakes the chip from System OFF when its SENSE level is met. A wakeup pin
// is therefore a pin number (port * 32 + pin), and it is configured as an input with the input buffer connected and no pull. The edge of the
// contract is a LEVEL here: Rising is SENSE High and Falling is SENSE Low, and the level is held until the pin leaves it. The SENSE
// register of the MDK is PIN_CNF[n].SENSE (nrf52840_bitfields.h, GPIO_PIN_CNF_SENSE).
//
// Voltage monitor. The POFCON threshold is 1.7 V to 2.8 V in 0.1 V steps (nrf52840_bitfields.h lines 8952 to 8995). The POFWARN event
// fires when the supply falls below the threshold; the nRF52840 has no event for the supply rising again, so the contract's onVoltageChange
// is called with low = true only, and IsVoltageLow() stays true until the monitor is disabled. The POFWARN interrupt shares POWER_CLOCK_IRQn
// with the USB supply events: the application's POWER_CLOCK_IRQHandler calls this IrqHandler() and the USB adapter's PowerIrqHandler(), and
// each clears only its own events.
//
// Reset cause. RESETREAS is cumulative and is cleared by writing a 1 to a field (nrf_power.h lines 804 to 827). Its mapping, most specific
// first: the System OFF, LPCOMP, NFC and VBUS wakeups are LowPowerWakeup; DOG is IndependentWatchdog; SREQ is Software; RESETPIN is Pin; LOCKUP
// and DIF are Unknown (the enum has no cause for them); no flag set is PowerOn. A brown-out is not separated from a power-on: with no flag
// set, nrf_power.h (lines 806 to 809) says it is either, so the port reports PowerOn.
//
// Not on the nRF52840, refused or reported as such: the LowPowerFault and OptionLoad causes (no such reset), the stop modes, the
// StopMainRegulator and StopLowPowerRegulator wakeups, and the wakeup pins of the STM32 (WKUP1 to WKUP3 are not on the chip).
//
// Errata. nrfx_power.c has no NRF_ERRATA_ check for the POWER events or for POFCON; none is applied here.
//
// SoftDevice. With a SoftDevice, the POWER and CLOCK events and the reset reason are handled through sd_power_* and sd_clock_*, and the
// SoftDevice's own enables of POFWARN and System OFF are the ones that run; see the wiki page. This port does not implement those paths.
class PowerAdapterNRF52 : public PowerAdapter<NRF_POWER_Type> {
public:
	// The modes of the port: the depth order of the contract, with the nRF52840's two modes at their places.
	static inline constexpr ModeOption Sleep { 0 };
	static inline constexpr ModeOption Stop { 1 };
	static inline constexpr ModeOption Shutdown { 2 };

	// The POFCON threshold fields, 1.7 V to 2.8 V (MDK nrf52840_bitfields.h lines 8952 to 8995).
	static inline constexpr ThresholdOption threshold1V7 { 0x4U };
	static inline constexpr ThresholdOption threshold1V8 { 0x5U };
	static inline constexpr ThresholdOption threshold1V9 { 0x6U };
	static inline constexpr ThresholdOption threshold2V0 { 0x7U };
	static inline constexpr ThresholdOption threshold2V1 { 0x8U };
	static inline constexpr ThresholdOption threshold2V2 { 0x9U };
	static inline constexpr ThresholdOption threshold2V3 { 0xAU };
	static inline constexpr ThresholdOption threshold2V4 { 0xBU };
	static inline constexpr ThresholdOption threshold2V5 { 0xCU };
	static inline constexpr ThresholdOption threshold2V6 { 0xDU };
	static inline constexpr ThresholdOption threshold2V7 { 0xEU };
	static inline constexpr ThresholdOption threshold2V8 { 0xFU };


private:
	// The pins of the GPIO ports: 32 per port, and 48 pins on the nRF52840 (P0 has 32 pins and P1 has 16).
	static constexpr uint8 pinsPerPort = 32U;
	static constexpr uint8 pinCount = 48U;

	// The POFCON threshold field starts at bit 1 and is four bits wide, and the POF enable is bit 0 (MDK lines 8976 to 8993).
	static constexpr uint32 pofcOnThresholdFirst = 4U;
	static constexpr uint32 pofcOnThresholdLast = 15U;

	bool voltageLow = false;


public:
	PowerAdapterNRF52() : PowerAdapter(NRF_POWER) {
	}


	// Sleep returns after the wakeup of any enabled interrupt. Shutdown does not return: the chip resets on the wakeup.
	virtual ResultStatus EnterLowPower(ModeOption mode) override {
		if(mode == Sleep) {
			__WFI();
			return ResultStatus::ok;
		}

		if(mode == Shutdown) {
			// nrf_power_system_off (nrf_power.h lines 1408 to 1417): the register is written, the write is completed, and the core waits.
			powerHandle->SYSTEMOFF = POWER_SYSTEMOFF_SYSTEMOFF_Enter;
			__DSB();
			while(true) {
				__WFE();
			}
		}

		return ResultStatus::invalidParameter;
	}


	// Configures the pin's SENSE as the wakeup of System OFF. The pin is an input with the input buffer connected and no pull.
	virtual ResultStatus EnableWakeupPin(WakeupPinOption pin, Edge edge) override {
		if(pin.Get() >= pinCount) {
			return ResultStatus::invalidParameter;
		}

		const uint32 sense = edge == Edge::Rising ? GPIO_PIN_CNF_SENSE_High : GPIO_PIN_CNF_SENSE_Low;
		NRF_GPIO_Type *port = PortOf(pin.Get());
		const uint32 index = pin.Get() % pinsPerPort;
		port->PIN_CNF[index] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
			(GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
			(GPIO_PIN_CNF_PULL_Disabled << GPIO_PIN_CNF_PULL_Pos) |
			(sense << GPIO_PIN_CNF_SENSE_Pos);
		return ResultStatus::ok;
	}


	// Clears the SENSE of the pin. The rest of its configuration is kept.
	virtual ResultStatus DisableWakeupPin(WakeupPinOption pin) override {
		if(pin.Get() >= pinCount) {
			return ResultStatus::invalidParameter;
		}

		NRF_GPIO_Type *port = PortOf(pin.Get());
		const uint32 index = pin.Get() % pinsPerPort;
		port->PIN_CNF[index] &= ~GPIO_PIN_CNF_SENSE_Msk;
		return ResultStatus::ok;
	}


	// The reset cause, from RESETREAS. The mapping is in the comment at the top of the class.
	virtual ResetCause GetResetCause() const override {
		const uint32 reasons = powerHandle->RESETREAS;

		if((reasons & (POWER_RESETREAS_OFF_Msk | POWER_RESETREAS_LPCOMP_Msk | POWER_RESETREAS_NFC_Msk | POWER_RESETREAS_VBUS_Msk)) != 0U) {
			return ResetCause::LowPowerWakeup;
		}

		if((reasons & POWER_RESETREAS_DOG_Msk) != 0U) {
			return ResetCause::IndependentWatchdog;
		}

		if((reasons & POWER_RESETREAS_SREQ_Msk) != 0U) {
			return ResetCause::Software;
		}

		if((reasons & POWER_RESETREAS_RESETPIN_Msk) != 0U) {
			return ResetCause::Pin;
		}

		if((reasons & (POWER_RESETREAS_LOCKUP_Msk | POWER_RESETREAS_DIF_Msk)) != 0U) {
			return ResetCause::Unknown;
		}

		return reasons == 0U ? ResetCause::PowerOn : ResetCause::Unknown;
	}


	// Writes back the set flags, which clears them (a field is cleared by writing 1, nrf_power.h lines 817 to 827).
	virtual void ClearResetCause() override {
		powerHandle->RESETREAS = powerHandle->RESETREAS;
	}


	// The pin that woke the chip from System OFF: the first pin with a SENSE set whose LATCH bit is set (MDK nrf52840.h, GPIO LATCH). The
	// latch is read, not cleared. notAvailable when the last start was not a System OFF wakeup, or no pin with SENSE latched.
	virtual Result<WakeupPinOption> GetWakeupPin() const override {
		if(GetResetCause() != ResetCause::LowPowerWakeup) {
			return { ResultStatus::notAvailable };
		}

		for(uint8 pin = 0; pin < pinCount; pin++) {
			const NRF_GPIO_Type *port = PortOf(pin);
			const uint32 index = pin % pinsPerPort;
			const bool sensed = (port->PIN_CNF[index] & GPIO_PIN_CNF_SENSE_Msk) != GPIO_PIN_CNF_SENSE_Disabled;
			if(sensed && ((port->LATCH >> index) & 1U) != 0U) {
				return Ok<WakeupPinOption>(WakeupPinOption(pin));
			}
		}

		return { ResultStatus::notAvailable };
	}


	// Sets the threshold and enables POFWARN. The interrupt of POFWARN is enabled here and its line is the BSP's to enable.
	virtual ResultStatus EnableVoltageMonitor(ThresholdOption threshold) override {
		if(threshold.Get() < pofcOnThresholdFirst || threshold.Get() > pofcOnThresholdLast) {
			return ResultStatus::invalidParameter;
		}

		powerHandle->INTENCLR = POWER_INTENCLR_POFWARN_Clear;
		powerHandle->EVENTS_POFWARN = 0U;
		const uint32 thresholdField = static_cast<uint32>(threshold.Get());
		powerHandle->POFCON = (thresholdField << POWER_POFCON_THRESHOLD_Pos) | (POWER_POFCON_POF_Enabled << POWER_POFCON_POF_Pos);
		voltageLow = false;
		powerHandle->INTENSET = POWER_INTENSET_POFWARN_Set;
		return ResultStatus::ok;
	}


	virtual ResultStatus DisableVoltageMonitor() override {
		powerHandle->INTENCLR = POWER_INTENCLR_POFWARN_Clear;
		powerHandle->POFCON = POWER_POFCON_POF_Disabled << POWER_POFCON_POF_Pos;
		voltageLow = false;
		return ResultStatus::ok;
	}


	// True after a POFWARN until the monitor is disabled. The nRF52840 gives no event for the supply rising again.
	virtual bool IsVoltageLow() const override {
		return voltageLow;
	}


	// Serves the POFWARN event. Other POWER events (the USB supply) are the USB adapter's, and they are not touched here.
	virtual void IrqHandler() override {
		if(powerHandle->EVENTS_POFWARN != 0U) {
			powerHandle->EVENTS_POFWARN = 0U;
			voltageLow = true;
			CallVoltageChange(true);
		}
	}


protected:
	// The monitor is off at start, and the POFWARN interrupt is off.
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		powerHandle->INTENCLR = POWER_INTENCLR_POFWARN_Clear;
		powerHandle->POFCON = POWER_POFCON_POF_Disabled << POWER_POFCON_POF_Pos;
		return AfterInitialization();
	}


private:
	static NRF_GPIO_Type *PortOf(uint8 pin) {
		return pin < pinsPerPort ? NRF_P0 : NRF_P1;
	}
};
