#pragma once
#include <Adapter/PowerAdapter.h>


using APower = class PowerAdapterF1;


// STM32F1 power port: Sleep, Stop (main or low-power regulator), Standby, the WKUP pin, the reset cause from RCC_CSR and the PVD
// on EXTI line 16 (RM0008 section 5, and section 7.3.10 for the reset flags). The F1 has one WKUP pin, on PA0.
//
// BSP must:
//  - Enable the PWR peripheral clock (RCC_APB1ENR PWREN) before the adapter is used. The adapter does not enable it.
//    EnableVoltageMonitor(), DisableVoltageMonitor(), EnableWakeupPin(), DisableWakeupPin() and EnterLowPower() (except Sleep)
//    return notReady while it is off, and they write nothing. ClearResetCause() clears RCC_CSR without the clock and
//    clears the PWR flags only when the clock is on.
//  - Read GetResetCause() and GetWakeupPin() first after a start, then call ClearResetCause(). The standby flag (PWR_CSR SBF) and
//    the wakeup flag (WUF) are kept across resets until CSBF and CWUF are written, and they read as 0 while the PWR clock is off.
//  - Enable PVD_IRQn in the NVIC and call IrqHandler() from PVD_IRQHandler(). The PVD is EXTI line 16.
//  - Configure the WKUP pin, PA0, as an input before the pin is armed. The hardware then forces it to input pull-down.
//  - For Stop, set up the EXTI line of each wakeup source (rising trigger, interrupt mode, and its NVIC line): the EXTI line of
//    PA0 is EXTI0, and the RTC alarm is EXTI line 17 (RM0008 section 10.2). Standby needs no EXTI line for the WKUP pin or the
//    RTC alarm.
//  - Keep the flash interface clock running in Sleep: the FLITFEN bit of RCC_AHBENR is left at its reset value (ES096 2.2.1).
//
// Wakeup: Sleep wakes on any interrupt. Stop wakes on any enabled EXTI line and keeps RAM; execution goes on after
// EnterLowPower() with the HSI as the clock, so the BSP restarts the clocks it needs. Standby wakes through a reset, so the BSP
// reads GetResetCause() and GetWakeupPin() first after the reset.


class PowerAdapterF1: public PowerAdapter<PWR_TypeDef> {
public:
	struct Mode {
		// The core waits for an interrupt; clocks and RAM keep running.
		static inline constexpr ModeOption Sleep                 { 0 };
		// Stop with the main regulator on: the fastest wakeup and the highest Stop current (RM0008 section 5.3.4, PWR_CR LPDS clear).
		static inline constexpr ModeOption StopMainRegulator     { 1 };
		// Stop with the regulator in low-power mode: the lower Stop current, at the cost of a slower wakeup (PWR_CR LPDS set).
		static inline constexpr ModeOption StopLowPowerRegulator { 2 };
		// RAM and registers are lost; the wakeup is a reset (RM0008 section 5.3.5, PWR_CR PDDS set).
		static inline constexpr ModeOption Standby               { 3 };
	};


	struct WakeupPin {
		// The WKUP pin is PA0 on the F1 (RM0008 section 5.4.2, EWUP).
		static inline constexpr WakeupPinOption WKUP1 { 1 };
	};


	struct Threshold {
		// The voltage at which the PVD output changes, from the PLS field of PWR_CR (RM0008 section 5.4.1).
		static inline constexpr ThresholdOption V2_2 { LL_PWR_PVDLEVEL_0 };
		static inline constexpr ThresholdOption V2_3 { LL_PWR_PVDLEVEL_1 };
		static inline constexpr ThresholdOption V2_4 { LL_PWR_PVDLEVEL_2 };
		static inline constexpr ThresholdOption V2_5 { LL_PWR_PVDLEVEL_3 };
		static inline constexpr ThresholdOption V2_6 { LL_PWR_PVDLEVEL_4 };
		static inline constexpr ThresholdOption V2_7 { LL_PWR_PVDLEVEL_5 };
		static inline constexpr ThresholdOption V2_8 { LL_PWR_PVDLEVEL_6 };
		static inline constexpr ThresholdOption V2_9 { LL_PWR_PVDLEVEL_7 };
	};


private:
	// The WKUP pins this adapter armed, as bits of the mask. Deinitialization() disarms these pins and no others.
	uint32 enabledWakeupMask = 0;
	// True while the PVD runs because this adapter started it. Deinitialization() stops the PVD only then.
	bool voltageMonitorEnabled = false;



public:
	PowerAdapterF1() = default;


	PowerAdapterF1(PWR_TypeDef *power): PowerAdapter(power) { }


	virtual ~PowerAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Sleep returns after the wakeup. Stop returns after the wakeup too, with the HSI as the clock. Standby does not return when
	// it is entered: the chip resets on wakeup, so a return means WFI did not enter the mode, and busy is reported.
	//
	// Stop is not entered while an EXTI line is pending or the RTC alarm flag is set; the hardware then ignores the Stop request
	// (RM0008 Table 14). The port returns busy and writes nothing in that case, so the caller clears the flags and retries.
	virtual ResultStatus EnterLowPower(ModeOption mode) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (mode == Mode::Sleep) {
			// SLEEPDEEP is cleared so WFI idles the core only. The write must complete before WFI.
			SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
			__DSB();
			__WFI();
			return ResultStatus::ok;
		}

		uint32 pwrMode = 0U;
		if (mode == Mode::StopMainRegulator) {
			pwrMode = LL_PWR_MODE_STOP_MAINREGU;
		} else if (mode == Mode::StopLowPowerRegulator) {
			pwrMode = LL_PWR_MODE_STOP_LPREGU;
		} else if (mode == Mode::Standby) {
			pwrMode = LL_PWR_MODE_STANDBY;
		} else {
			return ResultStatus::invalidParameter;
		}

		// Checked before any PWR write: with the clock off the writes are dropped and the mode is not selected.
		if (!IsPwrClockEnabled()) {
			return ResultStatus::notReady;
		}

		if (mode == Mode::Standby) {
			ClearWakeupForStandby();
			EnterDeepSleep(pwrMode);

			// Standby resets the chip on wakeup, so returning means WFI did not enter the mode (an interrupt was already
			// pending). The caller must not take that for a Standby entry.
			return ResultStatus::busy;
		}

		if (IsStopBlocked()) {
			return ResultStatus::busy;
		}

		EnterDeepSleep(pwrMode);

		return ResultStatus::ok;
	}


	virtual ResultStatus EnableWakeupPin(WakeupPinOption pin, Edge edge) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsWakeupPin(pin)) {
			return ResultStatus::invalidParameter;
		}

		// The F1 wakes on the rising edge of the WKUP pin only; there is no hardware for the falling edge.
		if (edge != Edge::Rising) {
			return ResultStatus::notSupported;
		}

		if (!IsPwrClockEnabled()) {
			return ResultStatus::notReady;
		}

		// EWUP arms the pin for Standby only. The pin wakes Stop only through its EXTI line, which the BSP sets up.
		powerHandle->CSR |= PWR_CSR_EWUP;
		enabledWakeupMask |= WakeupMaskOf(pin);

		return ResultStatus::ok;
	}


	virtual ResultStatus DisableWakeupPin(WakeupPinOption pin) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsWakeupPin(pin)) {
			return ResultStatus::invalidParameter;
		}

		if (!IsPwrClockEnabled()) {
			return ResultStatus::notReady;
		}

		powerHandle->CSR &= ~PWR_CSR_EWUP;
		enabledWakeupMask &= ~WakeupMaskOf(pin);

		return ResultStatus::ok;
	}


	virtual ResetCause GetResetCause() const override {
		uint32 csr = RCC->CSR;

		// The most specific cause comes first: a watchdog reset also sets the pin flag, and a standby wakeup is reported before
		// the power-on flag, which the chip sets on that restart too.
		if ((csr & RCC_CSR_LPWRRSTF) != 0) {
			return ResetCause::LowPowerFault;
		}

		if ((csr & RCC_CSR_WWDGRSTF) != 0) {
			return ResetCause::WindowWatchdog;
		}

		if ((csr & RCC_CSR_IWDGRSTF) != 0) {
			return ResetCause::IndependentWatchdog;
		}

		if ((csr & RCC_CSR_SFTRSTF) != 0) {
			return ResetCause::Software;
		}

		// SBF stays set until CSBF is written, so ClearResetCause() must run after each start.
		if (IsStandbyFlagSet()) {
			return ResetCause::LowPowerWakeup;
		}

		// The F1 has no brown-out flag: a brown-out reset sets PORRSTF like a power-on reset, so it reads as PowerOn.
		if ((csr & RCC_CSR_PORRSTF) != 0) {
			return ResetCause::PowerOn;
		}

		if ((csr & RCC_CSR_PINRSTF) != 0) {
			return ResetCause::Pin;
		}

		return ResetCause::Unknown;
	}


	virtual void ClearResetCause() override {
		// RMVF is in RCC_CSR and needs no PWR clock.
		RCC->CSR |= RCC_CSR_RMVF;

		// CSBF and CWUF are PWR writes. With the PWR clock off they are dropped, and SBF would stay set so the next start
		// reports a standby wakeup that did not happen.
		if (IsPwrClockEnabled()) {
			powerHandle->CR |= PWR_CR_CSBF | PWR_CR_CWUF;
		}
	}


	virtual Result<WakeupPinOption> GetWakeupPin() const override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsStandbyFlagSet() || (powerHandle->CSR & PWR_CSR_WUF) == 0) {
			return ResultStatus::notAvailable;
		}

		// WUF is also set by the RTC alarm wakeup from Standby. An alarm flag shows that the RTC was the source, so no pin is
		// named then.
		if (IsRtcAlarmFlagSet()) {
			return ResultStatus::notAvailable;
		}

		if ((powerHandle->CSR & PWR_CSR_EWUP) == 0) {
			return ResultStatus::notAvailable;
		}

		return WakeupPin::WKUP1;
	}


	virtual ResultStatus EnableVoltageMonitor(ThresholdOption threshold) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		uint32 level = threshold.Get();
		if ((level & ~PWR_CR_PLS) != 0) {
			return ResultStatus::invalidParameter;
		}

		if (!IsPwrClockEnabled()) {
			return ResultStatus::notReady;
		}

		// The PVD is switched off while the level and the EXTI line are set up. With PVDE off no edge is produced, so the
		// level change itself does not raise the interrupt.
		powerHandle->CR &= ~PWR_CR_PVDE;
		powerHandle->CR = (powerHandle->CR & ~PWR_CR_PLS) | level;

		// The EXTI line is armed before PVDE is set, so a crossing right after the monitor starts is not lost.
		LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_16);
		LL_EXTI_EnableRisingTrig_0_31(LL_EXTI_LINE_16);
		LL_EXTI_EnableFallingTrig_0_31(LL_EXTI_LINE_16);
		LL_EXTI_EnableIT_0_31(LL_EXTI_LINE_16);

		powerHandle->CR |= PWR_CR_PVDE;
		voltageMonitorEnabled = true;

		return ResultStatus::ok;
	}


	virtual ResultStatus DisableVoltageMonitor() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		StopVoltageMonitor();

		return ResultStatus::ok;
	}


	virtual bool IsVoltageLow() const override {
		if ((powerHandle->CR & PWR_CR_PVDE) == 0) {
			return false;
		}

		// PVDO is set while VDD is below the threshold.
		return (powerHandle->CSR & PWR_CSR_PVDO) != 0;
	}


	virtual inline void IrqHandler() override {
		if (LL_EXTI_IsActiveFlag_0_31(LL_EXTI_LINE_16) == 0) {
			return;
		}

		// The pending bit is cleared before PVDO is read: a crossing during the callback then raises a new interrupt
		// instead of being lost.
		LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_16);
		CallVoltageChange(IsVoltageLow());
	}


	// Turns the adapter off. The PVD and its EXTI line are stopped only when this adapter started them, and the WKUP pin is
	// disarmed only when this adapter armed it, so a PVD or a pin the BSP enabled stays on. The voltage level, the backup-domain
	// protection and the clock tree are not written. LL_PWR_DeInit() is not called, because it resets the whole PWR block
	// through RCC, which would drop those settings.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Without the PWR clock the register writes are lost, so the call must not report success.
		if (!IsPwrClockEnabled()) {
			return ResultStatus::notReady;
		}

		if (voltageMonitorEnabled) {
			StopVoltageMonitor();
		}

		if ((enabledWakeupMask & WakeupMaskOf(WakeupPin::WKUP1)) != 0) {
			powerHandle->CSR &= ~PWR_CSR_EWUP;
		}
		enabledWakeupMask = 0;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!IsPwrClockEnabled()) {
			return ResultStatus::notReady;
		}

		return AfterInitialization();
	}


private:
	bool IsPwrClockEnabled() const {
		return LL_APB1_GRP1_IsEnabledClock(LL_APB1_GRP1_PERIPH_PWR) != 0;
	}


	bool IsWakeupPin(WakeupPinOption pin) const {
		return pin == WakeupPin::WKUP1;
	}


	// One bit per pin, numbered by the pin option.
	static uint32 WakeupMaskOf(WakeupPinOption pin) {
		return 1U << pin.Get();
	}


	// Switches the PVD off and clears its EXTI line 16 (the PVD output), so no edge is left pending for the next start.
	void StopVoltageMonitor() {
		LL_EXTI_DisableIT_0_31(LL_EXTI_LINE_16);
		LL_EXTI_DisableRisingTrig_0_31(LL_EXTI_LINE_16);
		LL_EXTI_DisableFallingTrig_0_31(LL_EXTI_LINE_16);
		LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_16);

		powerHandle->CR &= ~PWR_CR_PVDE;
		voltageMonitorEnabled = false;
	}


	bool IsStandbyFlagSet() const {
		return (powerHandle->CSR & PWR_CSR_SBF) != 0;
	}


	// The RTC alarm sets ALRF in the RTC control register, which is kept in the backup domain until the BSP clears it.
	bool IsRtcAlarmFlagSet() const {
		return (RTC->CRL & RTC_CRL_ALRF) != 0;
	}


	// Stop is entered only when no EXTI line is pending and the RTC alarm flag is clear (RM0008 section 5.3.4, Table 14).
	bool IsStopBlocked() const {
		return EXTI->PR != 0 || IsRtcAlarmFlagSet();
	}


	// ES096 section 2.2.5: a wakeup flag left from an earlier start, or a wakeup source held high, can wake the chip at once or
	// mask the next wakeup. The sequence disables the pin, clears WUF, and enables the pin again before the mode is entered.
	void ClearWakeupForStandby() {
		bool wakeupWasEnabled = (powerHandle->CSR & PWR_CSR_EWUP) != 0;

		powerHandle->CSR &= ~PWR_CSR_EWUP;
		powerHandle->CR |= PWR_CR_CWUF;

		if (wakeupWasEnabled) {
			powerHandle->CSR |= PWR_CSR_EWUP;
		}
	}


	// PDDS and LPDS pick the mode and SLEEPDEEP makes WFI enter it. Both are cleared after WFI returns, so a later Sleep is
	// plain and a Standby that did not happen leaves no mode selected.
	void EnterDeepSleep(uint32 pwrMode) {
		powerHandle->CR = (powerHandle->CR & ~(PWR_CR_PDDS | PWR_CR_LPDS)) | pwrMode;
		SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;

		// The PWR and SCB writes must complete before WFI, or the core can enter the mode that was selected before.
		__DSB();
		__WFI();

		powerHandle->CR &= ~(PWR_CR_PDDS | PWR_CR_LPDS);
		SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
	}
};
