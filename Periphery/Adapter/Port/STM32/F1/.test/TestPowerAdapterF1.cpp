#include <VHAL.h>
#include <Stm32F1PowerSim.h>
#include <Adapter/Port/STM32/F1/PowerAdapterF1.h>
#include <cstdio>


// Host tests of the F1 power adapter on the PWR, RCC, SCB, EXTI and RTC register model. They check the clock refusals, the mode bits
// seen at WFI, the Stop refusal while an EXTI line is pending (RM0008 Table 14), the Standby sequence of ES096 section 2.2.5, the
// PVD on EXTI line 16, the reset cause order of RCC_CSR, and the wakeup pin report.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestPowerAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// Clears the model to reset, with the PWR clock on.
void ResetWithClock() {
	simPwr = PWR_TypeDef{};
	simRcc = RCC_TypeDef{};
	simScb = SCB_Type{};
	simExti = EXTI_TypeDef{};
	simRtc = RTC_TypeDef{};
	simApb1Enabled = LL_APB1_GRP1_PERIPH_PWR;
	simWfiCount = 0;
	simWfiCr = 0;
	simWfiSleepDeep = false;
	simDsbCount = 0;
}


// The reset cause of a set of RCC_CSR flags and a standby flag, read by the adapter.
PowerAdapterF1::ResetCause CauseOf(uint32 csrFlags, bool standbyFlag) {
	ResetWithClock();
	simRcc.CSR = csrFlags;
	if (standbyFlag) {
		simPwr.CSR |= PWR_CSR_SBF;
	}

	PowerAdapterF1 power(PWR);
	return power.GetResetCause();
}


void TestClockOffRefusesWithoutWrites() {
	ResetWithClock();
	simApb1Enabled = 0;

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF1::Threshold::V2_9) == ResultStatus::notReady);
	EXPECT(power.EnableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1, PowerAdapterF1::Edge::Rising) == ResultStatus::notReady);
	EXPECT(power.DisableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1) == ResultStatus::notReady);
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::StopMainRegulator) == ResultStatus::notReady);
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::Standby) == ResultStatus::notReady);

	EXPECT(simPwr.CR == 0);
	EXPECT(simPwr.CSR == 0);
	EXPECT(simExti.IMR == 0);
	EXPECT(simWfiCount == 0);

	// Sleep does not use the PWR registers, so it works with the clock off.
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::Sleep) == ResultStatus::ok);
	EXPECT(simWfiCount == 1);
}


void TestInvalidModeAndPinAreRefused() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnterLowPower(PowerAdapterF1::ModeOption { 7 }) == ResultStatus::invalidParameter);
	EXPECT(simWfiCount == 0);

	EXPECT(power.EnableWakeupPin(PowerAdapterF1::WakeupPinOption { 2 }, PowerAdapterF1::Edge::Rising) == ResultStatus::invalidParameter);
	EXPECT(power.DisableWakeupPin(PowerAdapterF1::WakeupPinOption { 2 }) == ResultStatus::invalidParameter);

	// The F1 wakes on the rising edge only, so a falling edge is refused and the pin stays as it was.
	EXPECT(power.EnableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1, PowerAdapterF1::Edge::Falling) == ResultStatus::notSupported);
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) == 0);
}


void TestWakeupPinArmsAndDisarms() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1, PowerAdapterF1::Edge::Rising) == ResultStatus::ok);
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) != 0);

	EXPECT(power.DisableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1) == ResultStatus::ok);
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) == 0);
}


void TestSleepLeavesTheDeepSleepBitsClear() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::Sleep) == ResultStatus::ok);
	EXPECT(simWfiCount == 1);
	EXPECT(!simWfiSleepDeep);
	EXPECT(simWfiCr == 0);
	EXPECT(simDsbCount == 1);
}


void TestStopMainRegulatorSelectsTheModeAndReturns() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::StopMainRegulator) == ResultStatus::ok);

	// At WFI: PDDS clear and LPDS clear select Stop with the main regulator, and SLEEPDEEP makes WFI enter it.
	EXPECT(simWfiCount == 1);
	EXPECT((simWfiCr & (PWR_CR_PDDS | PWR_CR_LPDS)) == 0);
	EXPECT(simWfiSleepDeep);

	// After the wakeup the mode bits and SLEEPDEEP are cleared again.
	EXPECT((simPwr.CR & (PWR_CR_PDDS | PWR_CR_LPDS)) == 0);
	EXPECT((simScb.SCR & SCB_SCR_SLEEPDEEP_Msk) == 0);
}


void TestStopLowPowerRegulatorSetsLpds() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::StopLowPowerRegulator) == ResultStatus::ok);

	EXPECT(simWfiCount == 1);
	EXPECT((simWfiCr & PWR_CR_LPDS) != 0);
	EXPECT((simWfiCr & PWR_CR_PDDS) == 0);
	EXPECT(simWfiSleepDeep);
}


void TestStopIsIgnoredByTheHardwareWhileAnExtiLineOrTheAlarmIsPending() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	simExti.PR = 1U << 3;
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::StopMainRegulator) == ResultStatus::busy);
	EXPECT(simWfiCount == 0);
	EXPECT(simPwr.CR == 0);

	simExti.PR = 0;
	simRtc.CRL = RTC_CRL_ALRF;
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::StopLowPowerRegulator) == ResultStatus::busy);
	EXPECT(simWfiCount == 0);
	EXPECT(simPwr.CR == 0);

	// Once the flags are clear, Stop is entered.
	simRtc.CRL = 0;
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::StopLowPowerRegulator) == ResultStatus::ok);
	EXPECT(simWfiCount == 1);
}


void TestStandbyRearmsThePinAndReportsBusyOnReturn() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1, PowerAdapterF1::Edge::Rising) == ResultStatus::ok);
	simPwr.CR |= PWR_CR_LPDS;

	// ES096 2.2.5: the pin is disabled, WUF is cleared and the pin is enabled again before Standby is entered.
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::Standby) == ResultStatus::busy);

	EXPECT(simWfiCount == 1);
	EXPECT((simWfiCr & PWR_CR_PDDS) != 0);
	EXPECT((simWfiCr & PWR_CR_LPDS) == 0);
	EXPECT(simWfiSleepDeep);
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) != 0);
	EXPECT((simPwr.CR & PWR_CR_CWUF) != 0);

	// The mode bits and SLEEPDEEP are cleared after the WFI returns.
	EXPECT((simPwr.CR & (PWR_CR_PDDS | PWR_CR_LPDS)) == 0);
	EXPECT((simScb.SCR & SCB_SCR_SLEEPDEEP_Msk) == 0);
}


void TestStandbyWithThePinDisabledLeavesItDisabled() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnterLowPower(PowerAdapterF1::Mode::Standby) == ResultStatus::busy);

	EXPECT((simPwr.CSR & PWR_CSR_EWUP) == 0);
	EXPECT((simWfiCr & PWR_CR_PDDS) != 0);
}


void TestVoltageMonitorArmsTheLevelAndExtiLine16() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF1::Threshold::V2_9) == ResultStatus::ok);
	EXPECT((simPwr.CR & PWR_CR_PLS) == PWR_CR_PLS_LEV7);
	EXPECT((simPwr.CR & PWR_CR_PVDE) != 0);
	EXPECT((simExti.IMR & LL_EXTI_LINE_16) != 0);
	EXPECT((simExti.RTSR & LL_EXTI_LINE_16) != 0);
	EXPECT((simExti.FTSR & LL_EXTI_LINE_16) != 0);

	EXPECT(power.EnableVoltageMonitor(PowerAdapterF1::Threshold::V2_5) == ResultStatus::ok);
	EXPECT((simPwr.CR & PWR_CR_PLS) == PWR_CR_PLS_LEV3);

	// A level outside the PLS field is refused and PVDE is not touched.
	simPwr.CR = 0;
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF1::ThresholdOption { 0x01 }) == ResultStatus::invalidParameter);
	EXPECT(simPwr.CR == 0);
}


void TestVoltageLowFollowsPvdoOnlyWhileThePvdRuns() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	simPwr.CSR = PWR_CSR_PVDO;
	EXPECT(!power.IsVoltageLow());

	simPwr.CR = PWR_CR_PVDE;
	EXPECT(power.IsVoltageLow());

	simPwr.CSR = 0;
	EXPECT(!power.IsVoltageLow());
}


void TestVoltageInterruptReportsFallAndRise() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	// The three counters are one object, so the callback captures one pointer: a Callback::Function holds two.
	struct VoltageLog {
		int lowCount = 0;
		int highCount = 0;
		bool lastLow = false;
	};
	VoltageLog log;
	int& lowCount = log.lowCount;
	int& highCount = log.highCount;
	bool& lastLow = log.lastLow;
	power.onVoltageChange = [&log](bool low) {
		log.lastLow = low;
		if (low) {
			log.lowCount++;
		} else {
			log.highCount++;
		}
	};

	EXPECT(power.EnableVoltageMonitor(PowerAdapterF1::Threshold::V2_7) == ResultStatus::ok);

	// VDD falls below the threshold: PVDO is set and EXTI line 16 is pending.
	simPwr.CSR |= PWR_CSR_PVDO;
	simExti.PR |= LL_EXTI_LINE_16;
	power.IrqHandler();
	EXPECT(lowCount == 1);
	EXPECT(lastLow);
	EXPECT((simExti.PR & LL_EXTI_LINE_16) == 0);

	// VDD rises above it again.
	simPwr.CSR &= ~PWR_CSR_PVDO;
	simExti.PR |= LL_EXTI_LINE_16;
	power.IrqHandler();
	EXPECT(highCount == 1);
	EXPECT(!lastLow);

	// Without the pending line nothing is reported.
	power.IrqHandler();
	EXPECT(lowCount == 1);
	EXPECT(highCount == 1);
}


void TestDisableVoltageMonitorDisarmsTheLine() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF1::Threshold::V2_2) == ResultStatus::ok);
	EXPECT(power.DisableVoltageMonitor() == ResultStatus::ok);

	EXPECT((simPwr.CR & PWR_CR_PVDE) == 0);
	EXPECT((simExti.IMR & LL_EXTI_LINE_16) == 0);
	EXPECT((simExti.RTSR & LL_EXTI_LINE_16) == 0);
	EXPECT((simExti.FTSR & LL_EXTI_LINE_16) == 0);
}


void TestResetCauseFollowsTheFlagOrder() {
	EXPECT(CauseOf(RCC_CSR_PORRSTF, false) == PowerAdapterF1::ResetCause::PowerOn);
	EXPECT(CauseOf(RCC_CSR_PINRSTF, false) == PowerAdapterF1::ResetCause::Pin);
	EXPECT(CauseOf(RCC_CSR_SFTRSTF, false) == PowerAdapterF1::ResetCause::Software);
	EXPECT(CauseOf(RCC_CSR_IWDGRSTF, false) == PowerAdapterF1::ResetCause::IndependentWatchdog);
	EXPECT(CauseOf(RCC_CSR_WWDGRSTF, false) == PowerAdapterF1::ResetCause::WindowWatchdog);
	EXPECT(CauseOf(RCC_CSR_LPWRRSTF, false) == PowerAdapterF1::ResetCause::LowPowerFault);
	EXPECT(CauseOf(0, false) == PowerAdapterF1::ResetCause::Unknown);

	// A watchdog reset also sets the pin flag: the watchdog is the more specific cause.
	EXPECT(CauseOf(RCC_CSR_WWDGRSTF | RCC_CSR_PINRSTF, false) == PowerAdapterF1::ResetCause::WindowWatchdog);

	// A standby wakeup is reported before the power-on flag that the restart may also set.
	EXPECT(CauseOf(RCC_CSR_PORRSTF, true) == PowerAdapterF1::ResetCause::LowPowerWakeup);
}


void TestClearResetCauseWritesFlagsOnlyWithTheClock() {
	ResetWithClock();

	PowerAdapterF1 power(PWR);
	simRcc.CSR = RCC_CSR_PORRSTF;
	power.ClearResetCause();
	EXPECT((simRcc.CSR & RCC_CSR_RMVF) != 0);
	EXPECT((simPwr.CR & (PWR_CR_CSBF | PWR_CR_CWUF)) == (PWR_CR_CSBF | PWR_CR_CWUF));

	ResetWithClock();
	simApb1Enabled = 0;
	power.ClearResetCause();
	EXPECT((simRcc.CSR & RCC_CSR_RMVF) != 0);
	EXPECT(simPwr.CR == 0);
}


void TestWakeupPinIsReportedOnlyForAPinWakeup() {
	ResetWithClock();
	PowerAdapterF1 power(PWR);

	// No standby flag: the last start was not a standby wakeup.
	simPwr.CSR = PWR_CSR_WUF | PWR_CSR_EWUP;
	EXPECT(power.GetWakeupPin().IsErr());

	// Standby and wakeup flags with the pin armed: the pin woke the chip.
	simPwr.CSR = PWR_CSR_SBF | PWR_CSR_WUF | PWR_CSR_EWUP;
	Result<PowerAdapterF1::WakeupPinOption> pin = power.GetWakeupPin();
	EXPECT(pin.IsOk());
	EXPECT(pin.IsOk() && pin.Value() == PowerAdapterF1::WakeupPin::WKUP1);

	// No wakeup flag: nothing woke the chip.
	simPwr.CSR = PWR_CSR_SBF | PWR_CSR_EWUP;
	EXPECT(power.GetWakeupPin().IsErr());

	// The pin is not armed, so the wakeup came from another source.
	simPwr.CSR = PWR_CSR_SBF | PWR_CSR_WUF;
	EXPECT(power.GetWakeupPin().IsErr());

	// The RTC alarm also sets WUF: the alarm flag names the RTC as the source.
	simPwr.CSR = PWR_CSR_SBF | PWR_CSR_WUF | PWR_CSR_EWUP;
	simRtc.CRL = RTC_CRL_ALRF;
	EXPECT(power.GetWakeupPin().IsErr());
}


}


int main() {
	TestClockOffRefusesWithoutWrites();
	TestInvalidModeAndPinAreRefused();
	TestWakeupPinArmsAndDisarms();
	TestSleepLeavesTheDeepSleepBitsClear();
	TestStopMainRegulatorSelectsTheModeAndReturns();
	TestStopLowPowerRegulatorSetsLpds();
	TestStopIsIgnoredByTheHardwareWhileAnExtiLineOrTheAlarmIsPending();
	TestStandbyRearmsThePinAndReportsBusyOnReturn();
	TestStandbyWithThePinDisabledLeavesItDisabled();
	TestVoltageMonitorArmsTheLevelAndExtiLine16();
	TestVoltageLowFollowsPvdoOnlyWhileThePvdRuns();
	TestVoltageInterruptReportsFallAndRise();
	TestDisableVoltageMonitorDisarmsTheLine();
	TestResetCauseFollowsTheFlagOrder();
	TestClearResetCauseWritesFlagsOnlyWithTheClock();
	TestWakeupPinIsReportedOnlyForAPinWakeup();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPowerAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPowerAdapterF1: all checks passed\n");
	return 0;
}
