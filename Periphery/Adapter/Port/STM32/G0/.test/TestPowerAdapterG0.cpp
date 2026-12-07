#include <Stm32G0PwrSim.h>
#include <Protocols/USB/.test/shim/VHAL.h>
#include <Adapter/Port/STM32/G0/PowerAdapterG0.h>
#include <cstdint>
#include <cstdio>
#include <functional>


// Register-level cases of the G0 power adapter on the model of Stm32G0PwrSim.h: the stop of the PVD and of the wakeup pins in
// Deinitialization() (RM0444 sections on PWR_CR2, PWR_CR3 and the PVD EXTI line 16). The PVD is stopped only when
// EnableVoltageMonitor() started it, so a PVD the BSP started stays on. The refusals with noInit,
// the untouched voltage scaling (PWR_CR1.VOS), the hooks and the destructor.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPowerAdapterG0.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define G0_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// Resets the model to an idle part, with the PWR clock on or off, and the Standby flag clear.
void ResetModel(bool powerClockOn) {
	FakePwrRegisters = PWR_TypeDef{};
	FakeRccRegisters = RCC_TypeDef{};
	FakeExtiRegisters = EXTI_TypeDef{};
	FakeSleepDeepBit = 0;
	if (powerClockOn) {
		FakeRccRegisters.APBENR1 = LL_APB1_GRP1_PERIPH_PWR;
	}
}


// A started adapter with the voltage monitor and two wakeup pins on, and a voltage scaling that Deinitialization() must keep.
void StartWithMonitorAndPins(PowerAdapterG0& adapter) {
	adapter.SetParameters(PowerAdapterG0::Parameters{});
	adapter.EnableVoltageMonitor(PowerAdapterG0::Threshold::V2_20);
	adapter.EnableWakeupPin(PowerAdapterG0::WakeupPin::WKUP1, PowerAdapterG0::Edge::Rising);
	adapter.EnableWakeupPin(PowerAdapterG0::WakeupPin::WKUP6, PowerAdapterG0::Edge::Falling);
}


// Deinitialization() turns off the PVD and its EXTI line, and the wakeup pins the adapter enabled. The voltage scaling and the
// low-power mode in PWR_CR1 are not written at all, and the PVD levels stay as they were. Another EXTI line is left on.
void TestDeinitializationTurnsOffMonitorAndPins() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	FakePwrRegisters.CR1 = PWR_CR1_VOS_1 | PWR_CR1_LPMS_1;
	uint32_t cr1Before = FakePwrRegisters.CR1;
	FakeExtiRegisters.IMR1 = 0x1U;
	StartWithMonitorAndPins(adapter);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, PWR_CR2_PVDE);
	G0_EQ(FakeExtiRegisters.IMR1 & LL_EXTI_LINE_16, LL_EXTI_LINE_16);

	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);

	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, 0);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDFT_Msk, LL_PWR_PVDLLEVEL_1);
	G0_EQ(FakeExtiRegisters.IMR1 & LL_EXTI_LINE_16, 0);
	G0_EQ(FakeExtiRegisters.RTSR1 & LL_EXTI_LINE_16, 0);
	G0_EQ(FakeExtiRegisters.FTSR1 & LL_EXTI_LINE_16, 0);
	G0_EQ(FakePwrRegisters.CR3, 0);
	G0_EQ(FakePwrRegisters.CR1, cr1Before);
	G0_EQ(FakeExtiRegisters.IMR1, 0x1U);
}


// The wakeup pins are written through PWR, so without the PWR clock Deinitialization() returns notReady and changes nothing.
void TestDeinitializationWithoutPowerClockChangesNothing() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	StartWithMonitorAndPins(adapter);
	FakeRccRegisters.APBENR1 = 0;

	G0_EQ(adapter.Deinitialization(), ResultStatus::notReady);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, PWR_CR2_PVDE);
	G0_EQ(FakePwrRegisters.CR3 & PWR_CR3_EWUP1, PWR_CR3_EWUP1);

	G0_EQ(adapter.DisableVoltageMonitor(), ResultStatus::ok);
}


// A failing before-hook changes nothing: the monitor and the pins stay on, and the adapter stays initialized.
void TestBeforeHookFailureChangesNothing() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	StartWithMonitorAndPins(adapter);
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	G0_EQ(adapter.Deinitialization(), ResultStatus::error);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, PWR_CR2_PVDE);
	G0_EQ(FakePwrRegisters.CR3 & PWR_CR3_EWUP1, PWR_CR3_EWUP1);
	G0_EQ(adapter.DisableVoltageMonitor(), ResultStatus::ok);
}


// The before-hook sees the monitor still on, and the after-hook runs once the monitor and the pins are off.
void TestHooksRunAroundTheDeinitialization() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	StartWithMonitorAndPins(adapter);

	bool monitorOnInBeforeHook = false;
	bool monitorOffInAfterHook = false;
	adapter.beforePeripheryDeinitialization = [&monitorOnInBeforeHook]() -> ResultStatus {
		monitorOnInBeforeHook = (FakePwrRegisters.CR2 & PWR_CR2_PVDE) != 0;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&monitorOffInAfterHook]() -> ResultStatus {
		monitorOffInAfterHook = (FakePwrRegisters.CR2 & PWR_CR2_PVDE) == 0 && FakePwrRegisters.CR3 == 0;
		return ResultStatus::ok;
	};

	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);
	G0_EQ(monitorOnInBeforeHook, 1);
	G0_EQ(monitorOffInAfterHook, 1);
}


// After Deinitialization(), every operation that returns a status is refused with noInit before it touches the model.
void TestOperationsRefusedAfterDeinitialization() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	StartWithMonitorAndPins(adapter);
	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);

	G0_EQ(adapter.EnterLowPower(PowerAdapterG0::Mode::Sleep), ResultStatus::noInit);
	G0_EQ(adapter.EnterLowPower(PowerAdapterG0::Mode::Stop0), ResultStatus::noInit);
	G0_EQ(adapter.EnableWakeupPin(PowerAdapterG0::WakeupPin::WKUP2, PowerAdapterG0::Edge::Rising), ResultStatus::noInit);
	G0_EQ(adapter.DisableWakeupPin(PowerAdapterG0::WakeupPin::WKUP2), ResultStatus::noInit);
	G0_EQ(adapter.GetWakeupPin().IsErr(), 1);
	G0_EQ(adapter.EnableVoltageMonitor(PowerAdapterG0::Threshold::V2_20), ResultStatus::noInit);
	G0_EQ(adapter.DisableVoltageMonitor(), ResultStatus::noInit);
	G0_EQ(FakePwrRegisters.CR3 & PWR_CR3_EWUP2, 0);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, 0);
}


// SetParameters() after Deinitialization() sets the state again, and the operations work.
void TestSetParametersRestoresOperations() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	StartWithMonitorAndPins(adapter);
	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);

	G0_EQ(adapter.SetParameters(PowerAdapterG0::Parameters{}), ResultStatus::ok);
	G0_EQ(adapter.EnableWakeupPin(PowerAdapterG0::WakeupPin::WKUP2, PowerAdapterG0::Edge::Rising), ResultStatus::ok);
	G0_EQ(adapter.EnableVoltageMonitor(PowerAdapterG0::Threshold::V2_20), ResultStatus::ok);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, PWR_CR2_PVDE);
}


// The destructor turns an initialized adapter off. A never-initialized adapter's destructor writes nothing.
void TestDestructorDeinitializesOnlyAnInitializedAdapter() {
	ResetModel(true);
	{
		PowerAdapterG0 adapter(PWR);
		StartWithMonitorAndPins(adapter);
	}
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, 0);
	G0_EQ(FakePwrRegisters.CR3, 0);

	ResetModel(true);
	FakePwrRegisters.CR2 = PWR_CR2_PVDE;
	{
		PowerAdapterG0 adapter(PWR);
	}
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, PWR_CR2_PVDE);
}


// A wakeup pin the BSP enabled in PWR itself is not the adapter's to turn off, so Deinitialization() leaves it set. The pins
// the adapter enabled (WKUP1 and WKUP6 here) are turned off.
void TestPinEnabledOutsideAdapterStaysEnabled() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	StartWithMonitorAndPins(adapter);
	FakePwrRegisters.CR3 |= PWR_CR3_EWUP2;

	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);
	G0_EQ(FakePwrRegisters.CR3 & PWR_CR3_EWUP2, PWR_CR3_EWUP2);
	G0_EQ(FakePwrRegisters.CR3 & PWR_CR3_EWUP1, 0);
	G0_EQ(FakePwrRegisters.CR3 & PWR_CR3_EWUP6, 0);
}


// A pin the adapter enabled and then disabled is not its to turn off again, so a later enable of that pin by the BSP stays on.
void TestPinEnabledAndDisabledThroughAdapterIsLeftAlone() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	G0_EQ(adapter.SetParameters(PowerAdapterG0::Parameters{}), ResultStatus::ok);
	G0_EQ(adapter.EnableWakeupPin(PowerAdapterG0::WakeupPin::WKUP2, PowerAdapterG0::Edge::Rising), ResultStatus::ok);
	G0_EQ(adapter.DisableWakeupPin(PowerAdapterG0::WakeupPin::WKUP2), ResultStatus::ok);
	FakePwrRegisters.CR3 |= PWR_CR3_EWUP2;

	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);
	G0_EQ(FakePwrRegisters.CR3 & PWR_CR3_EWUP2, PWR_CR3_EWUP2);
}


// A PVD the BSP started, with its EXTI line 16 set up by the BSP, is still on with that line after the adapter is initialized and
// deinitialized.
void TestDeinitializationKeepsBspStartedPvd() {
	ResetModel(true);
	FakePwrRegisters.CR2 = PWR_CR2_PVDE;
	FakeExtiRegisters.IMR1 = LL_EXTI_LINE_16;
	FakeExtiRegisters.RTSR1 = LL_EXTI_LINE_16;
	FakeExtiRegisters.FTSR1 = LL_EXTI_LINE_16;
	PowerAdapterG0 adapter(PWR);
	G0_EQ(adapter.SetParameters(PowerAdapterG0::Parameters{}), ResultStatus::ok);

	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, PWR_CR2_PVDE);
	G0_EQ(FakeExtiRegisters.IMR1 & LL_EXTI_LINE_16, LL_EXTI_LINE_16);
	G0_EQ(FakeExtiRegisters.RTSR1 & LL_EXTI_LINE_16, LL_EXTI_LINE_16);
	G0_EQ(FakeExtiRegisters.FTSR1 & LL_EXTI_LINE_16, LL_EXTI_LINE_16);
}


// A PVD that EnableVoltageMonitor() started is stopped by Deinitialization(), together with its EXTI line 16.
void TestDeinitializationStopsPvdTheAdapterStarted() {
	ResetModel(true);
	PowerAdapterG0 adapter(PWR);
	G0_EQ(adapter.SetParameters(PowerAdapterG0::Parameters{}), ResultStatus::ok);
	G0_EQ(adapter.EnableVoltageMonitor(PowerAdapterG0::Threshold::V2_20), ResultStatus::ok);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, PWR_CR2_PVDE);

	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);
	G0_EQ(FakePwrRegisters.CR2 & PWR_CR2_PVDE, 0);
	G0_EQ(FakeExtiRegisters.IMR1 & LL_EXTI_LINE_16, 0);
}


} // namespace


int main() {
	TestDeinitializationTurnsOffMonitorAndPins();
	TestDeinitializationWithoutPowerClockChangesNothing();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunAroundTheDeinitialization();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorDeinitializesOnlyAnInitializedAdapter();
	TestPinEnabledOutsideAdapterStaysEnabled();
	TestPinEnabledAndDisabledThroughAdapterIsLeftAlone();
	TestDeinitializationKeepsBspStartedPvd();
	TestDeinitializationStopsPvdTheAdapterStarted();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPowerAdapterG0: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPowerAdapterG0: all checks passed\n");
	return 0;
}
