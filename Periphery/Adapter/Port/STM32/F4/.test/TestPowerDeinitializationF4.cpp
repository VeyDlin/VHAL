#include <VHAL.h>
#include <Stm32F4PowerSim.h>
#include <Adapter/Port/STM32/F4/PowerAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 power port's Deinitialization(). It turns off the PVD with its EXTI line only when EnableVoltageMonitor()
// started it, and the wakeup pin that the port armed, and leaves the voltage scaling, the backup-domain access and the other
// EXTI lines alone. A PVD the BSP started stays on. The register model is in shim/Stm32F4PowerSim.h.


namespace {


int failureCount = 0;

PWR_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestPowerDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The EXTI line of an EXTI line 17 (RTC alarm), which the port does not own.
constexpr uint32 rtcAlarmLine = 1U << 17;
constexpr uint32 neighbourBits = PWR_CR_VOS | PWR_CR_DBP;


// The part with the PWR clock on, the neighbours set, and the port's lines clear.
void ResetCase() {
	regs = PWR_TypeDef{};
	regs.CR = neighbourBits;
	simRcc = RCC_TypeDef{};
	simScb = SCB_Type{};
	simRtc = RTC_TypeDef{};
	simExtiImr = 0;
	simExtiRtsr = 0;
	simExtiFtsr = 0;
	simExtiPr = 0;
	simPwrClockEnabled = true;
}


// Every operation that returns a status, as the caller reaches it.
void ExpectAllOperationsRefused(PowerAdapterF4& power) {
	EXPECT(power.EnterLowPower(PowerAdapterF4::Mode::StopMainRegulator) == ResultStatus::noInit);
	EXPECT(power.EnableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1, PowerAdapterF4::Edge::Rising) == ResultStatus::noInit);
	EXPECT(power.DisableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1) == ResultStatus::noInit);
	EXPECT(power.GetWakeupPin().IsErr());
	EXPECT(power.GetWakeupPin().Error() == ResultStatus::noInit);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF4::Threshold::V2_7) == ResultStatus::noInit);
	EXPECT(power.DisableVoltageMonitor() == ResultStatus::noInit);
}


// The call turns the voltage monitor and its EXTI line off, and the wakeup pin off. The neighbours keep their bits.
void TestDeinitializationTurnsOffMonitorAndWakeupOnly() {
	ResetCase();
	PowerAdapterF4 power(&regs);

	power.SetParameters(PowerAdapterF4::Parameters{});
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF4::Threshold::V2_7) == ResultStatus::ok);
	EXPECT(power.EnableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1, PowerAdapterF4::Edge::Rising) == ResultStatus::ok);
	simExtiImr |= rtcAlarmLine;
	simExtiRtsr |= rtcAlarmLine;
	EXPECT((regs.CR & PWR_CR_PVDE) != 0);
	EXPECT((regs.CSR & PWR_CSR_EWUP) != 0);

	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT((regs.CR & PWR_CR_PVDE) == 0);
	EXPECT((simExtiImr & LL_EXTI_LINE_16) == 0);
	EXPECT((regs.CSR & PWR_CSR_EWUP) == 0);
	EXPECT((regs.CR & neighbourBits) == neighbourBits);
	EXPECT((simExtiImr & rtcAlarmLine) != 0);
	EXPECT((simExtiRtsr & rtcAlarmLine) != 0);
}


// After Deinitialization() every operation that returns a status is refused.
void TestOperationsRefusedAfterDeinitialization() {
	ResetCase();
	PowerAdapterF4 power(&regs);

	power.SetParameters(PowerAdapterF4::Parameters{});
	EXPECT(power.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(power);
}


// SetParameters() after the deinitialization brings the monitor and the wakeup pin back.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetCase();
	PowerAdapterF4 power(&regs);

	power.SetParameters(PowerAdapterF4::Parameters{});
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT(power.SetParameters(PowerAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF4::Threshold::V2_7) == ResultStatus::ok);
	EXPECT((regs.CR & PWR_CR_PVDE) != 0);
	EXPECT(power.EnableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1, PowerAdapterF4::Edge::Rising) == ResultStatus::ok);
	EXPECT((regs.CSR & PWR_CSR_EWUP) != 0);
}


// The hooks run in order, and the after-hook sees the monitor off.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	PowerAdapterF4 power(&regs);
	std::vector<int> order;
	bool monitorOffAtAfter = false;

	power.SetParameters(PowerAdapterF4::Parameters{});
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF4::Threshold::V2_7) == ResultStatus::ok);
	power.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	power.afterPeripheryDeinitialization = [&order, &monitorOffAtAfter]() -> ResultStatus {
		order.push_back(3);
		monitorOffAtAfter = (regs.CR & PWR_CR_PVDE) == 0;
		return ResultStatus::ok;
	};

	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(monitorOffAtAfter);
}


// A failing before-hook changes nothing: the monitor stays on, and the after-hook does not run.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	PowerAdapterF4 power(&regs);
	int afterCalls = 0;

	power.SetParameters(PowerAdapterF4::Parameters{});
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF4::Threshold::V2_7) == ResultStatus::ok);
	power.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::error; };
	power.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(power.Deinitialization() == ResultStatus::error);
	EXPECT((regs.CR & PWR_CR_PVDE) != 0);
	EXPECT(afterCalls == 0);
	EXPECT(power.GetWakeupPin().Error() == ResultStatus::notAvailable);
}


// A PWR clock that is off makes the wakeup step return notReady. The state stays initialized, so the operations still run.
void TestClockOffReturnsNotReadyAndKeepsState() {
	ResetCase();
	PowerAdapterF4 power(&regs);

	power.SetParameters(PowerAdapterF4::Parameters{});
	EXPECT(power.EnableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1, PowerAdapterF4::Edge::Rising) == ResultStatus::ok);
	simPwrClockEnabled = false;

	EXPECT(power.Deinitialization() == ResultStatus::notReady);
	EXPECT((regs.CSR & PWR_CSR_EWUP) != 0);
	EXPECT(power.GetWakeupPin().Error() == ResultStatus::notAvailable);
}


// A never-initialized port has nothing to turn off, so its destructor leaves the wakeup bit alone.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	regs.CSR = PWR_CSR_EWUP;
	{
		PowerAdapterF4 power(&regs);
	}
	EXPECT((regs.CSR & PWR_CSR_EWUP) != 0);
}


// An initialized port turns its wakeup pin off when it goes out of scope.
void TestInitializedDestructorTurnsWakeupOff() {
	ResetCase();
	{
		PowerAdapterF4 power(&regs);
		power.SetParameters(PowerAdapterF4::Parameters{});
		EXPECT(power.EnableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1, PowerAdapterF4::Edge::Rising) == ResultStatus::ok);
	}
	EXPECT((regs.CSR & PWR_CSR_EWUP) == 0);
}


// A wakeup pin the BSP set in PWR_CSR itself is not the port's to turn off, so Deinitialization() leaves it set. The port never
// enabled that pin here.
void TestPinEnabledOutsideAdapterStaysEnabled() {
	ResetCase();
	PowerAdapterF4 power(&regs);

	power.SetParameters(PowerAdapterF4::Parameters{});
	regs.CSR |= PWR_CSR_EWUP;

	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT((regs.CSR & PWR_CSR_EWUP) != 0);
}


// A wakeup pin the port enabled and then disabled is not its to turn off again, so a later enable of that pin by the BSP stays on.
void TestPinEnabledAndDisabledThroughAdapterIsLeftAlone() {
	ResetCase();
	PowerAdapterF4 power(&regs);

	power.SetParameters(PowerAdapterF4::Parameters{});
	EXPECT(power.EnableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1, PowerAdapterF4::Edge::Rising) == ResultStatus::ok);
	EXPECT(power.DisableWakeupPin(PowerAdapterF4::WakeupPin::WKUP1) == ResultStatus::ok);
	regs.CSR |= PWR_CSR_EWUP;

	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT((regs.CSR & PWR_CSR_EWUP) != 0);
}


// A PVD the BSP started, with its EXTI line 16 set up by the BSP, is still on with that line after the port is initialized and
// deinitialized.
void TestDeinitializationKeepsPvdTheBspStarted() {
	ResetCase();
	regs.CR |= PWR_CR_PVDE;
	simExtiImr |= LL_EXTI_LINE_16;
	simExtiRtsr |= LL_EXTI_LINE_16;
	simExtiFtsr |= LL_EXTI_LINE_16;
	PowerAdapterF4 power(&regs);

	EXPECT(power.SetParameters(PowerAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT((regs.CR & PWR_CR_PVDE) != 0);
	EXPECT((simExtiImr & LL_EXTI_LINE_16) != 0);
	EXPECT((simExtiRtsr & LL_EXTI_LINE_16) != 0);
	EXPECT((simExtiFtsr & LL_EXTI_LINE_16) != 0);
}


// A PVD that EnableVoltageMonitor() started is stopped by Deinitialization(), together with its EXTI line 16.
void TestDeinitializationStopsPvdTheAdapterStarted() {
	ResetCase();
	PowerAdapterF4 power(&regs);

	EXPECT(power.SetParameters(PowerAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterF4::Threshold::V2_7) == ResultStatus::ok);
	EXPECT((regs.CR & PWR_CR_PVDE) != 0);
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT((regs.CR & PWR_CR_PVDE) == 0);
	EXPECT((simExtiImr & LL_EXTI_LINE_16) == 0);
}


}


int main() {
	TestDeinitializationTurnsOffMonitorAndWakeupOnly();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestClockOffReturnsNotReadyAndKeepsState();
	TestNeverInitializedDestructorDoesNothing();
	TestInitializedDestructorTurnsWakeupOff();
	TestPinEnabledOutsideAdapterStaysEnabled();
	TestPinEnabledAndDisabledThroughAdapterIsLeftAlone();
	TestDeinitializationKeepsPvdTheBspStarted();
	TestDeinitializationStopsPvdTheAdapterStarted();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPowerDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPowerDeinitializationF4: all checks passed\n");
	return 0;
}
