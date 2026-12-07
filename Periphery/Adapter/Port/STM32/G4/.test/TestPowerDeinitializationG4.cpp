#include <Stm32G4PowerSim.h>
#include <VHAL.h>
#include <Adapter/Port/STM32/G4/PowerAdapterG4.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 power adapter's Deinitialization(). The adapter stops the PVD and its EXTI line 16 only when
// EnableVoltageMonitor() started them, and it stops the wakeup pins it enabled. A PVD the BSP started stays on.
// LL_PWR_DeInit() is not called, because it resets the whole PWR block; the voltage scaling and the backup-domain protection
// in PWR_CR1 must come out as they went in. The register model is in shim/Stm32G4PowerSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestPowerDeinitializationG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class PowerStateProbe: public PowerAdapterG4 {
public:
	PowerStateProbe(): PowerAdapterG4(PWR) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// The voltage scaling field and the backup-domain protection bit, set as the BSP's clock tree leaves them.
constexpr uint32 VoltageScaleField = 0x2U << 9;
constexpr uint32 OtherExtiLine = 1U << 5;


// The PWR clock on, no register set, and the reset flags clear. The voltage scaling and the backup-domain bit are the BSP's.
void ResetCase() {
	simPwr = PWR_TypeDef{};
	simPwrClockEnabled = true;
	simRccCsr = 0;
	simSleepDeep = false;
	simExtiImr = 0;
	simExtiRtsr = 0;
	simExtiFtsr = 0;
	simExtiPr = 0;
	simPwr.CR1 = VoltageScaleField | PWR_CR1_DBP_Msk;
}


void Bind(PowerStateProbe& power) {
	EXPECT(power.SetParameters(PowerAdapterG4::Parameters{}) == ResultStatus::ok);
}


// The voltage scaling and the backup-domain bit are the BSP's, so a deinitialization leaves PWR_CR1 as it was.
void TestDeinitializationKeepsVoltageScalingAndBackupProtection() {
	ResetCase();
	PowerStateProbe power;
	Bind(power);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	uint32 cr1Before = simPwr.CR1;

	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT(simPwr.CR1 == cr1Before);
	EXPECT((simPwr.CR1 & PWR_CR1_VOS_Msk) == VoltageScaleField);
	EXPECT((simPwr.CR1 & PWR_CR1_DBP_Msk) != 0);
	EXPECT(power.State() == IAdapter::PeripheryState::deinitialized);
}


// The PVD is off, and its EXTI line 16 is masked and its triggers are off. Another EXTI line of the BSP stays on.
void TestMonitorStoppedAndOtherExtiLineKept() {
	ResetCase();
	PowerStateProbe power;
	Bind(power);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	simExtiImr |= OtherExtiLine;
	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) != 0);

	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) == 0);
	EXPECT((simExtiImr & LL_EXTI_LINE_16) == 0);
	EXPECT((simExtiRtsr & LL_EXTI_LINE_16) == 0);
	EXPECT((simExtiFtsr & LL_EXTI_LINE_16) == 0);
	EXPECT((simExtiImr & OtherExtiLine) != 0);
}


// A pin the adapter enabled is disabled; a pin the BSP enabled itself stays on. A pin the adapter disabled earlier is not its to turn
// off again.
void TestWakeupPinsDisabledOnlyWhenAdapterEnabledThem() {
	ResetCase();
	PowerStateProbe power;
	Bind(power);
	EXPECT(power.EnableWakeupPin(PowerAdapterG4::WakeupPin::WKUP1, PowerAdapterG4::Edge::Rising) == ResultStatus::ok);
	EXPECT(power.EnableWakeupPin(PowerAdapterG4::WakeupPin::WKUP2, PowerAdapterG4::Edge::Rising) == ResultStatus::ok);
	EXPECT(power.DisableWakeupPin(PowerAdapterG4::WakeupPin::WKUP2) == ResultStatus::ok);
	simPwr.CR3 |= LL_PWR_WAKEUP_PIN3;
	simPwr.CR3 |= LL_PWR_WAKEUP_PIN2;
	EXPECT((simPwr.CR3 & LL_PWR_WAKEUP_PIN1) != 0);

	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT((simPwr.CR3 & LL_PWR_WAKEUP_PIN1) == 0);
	EXPECT((simPwr.CR3 & LL_PWR_WAKEUP_PIN2) != 0);
	EXPECT((simPwr.CR3 & LL_PWR_WAKEUP_PIN3) != 0);
}


// After the call every operation that returns a status returns noInit, and none of them touches the registers. A following
// SetParameters() brings the adapter back, and the monitor starts again.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	PowerStateProbe power;
	Bind(power);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	PWR_TypeDef before = simPwr;
	uint32 imrBefore = simExtiImr;

	EXPECT(power.EnterLowPower(PowerAdapterG4::Mode::Sleep) == ResultStatus::noInit);
	EXPECT(power.EnterLowPower(PowerAdapterG4::Mode::Stop0) == ResultStatus::noInit);
	EXPECT(power.EnableWakeupPin(PowerAdapterG4::WakeupPin::WKUP1, PowerAdapterG4::Edge::Rising) == ResultStatus::noInit);
	EXPECT(power.DisableWakeupPin(PowerAdapterG4::WakeupPin::WKUP1) == ResultStatus::noInit);
	EXPECT(power.GetWakeupPin().IsErr());
	EXPECT(power.GetWakeupPin().Error() == ResultStatus::noInit);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::noInit);
	EXPECT(power.DisableVoltageMonitor() == ResultStatus::noInit);

	EXPECT(simPwr.CR1 == before.CR1);
	EXPECT(simPwr.CR2 == before.CR2);
	EXPECT(simPwr.CR3 == before.CR3);
	EXPECT(simPwr.CR4 == before.CR4);
	EXPECT(simPwr.SR1 == before.SR1);
	EXPECT(simExtiImr == imrBefore);
	EXPECT(simSleepDeep == false);

	Bind(power);
	EXPECT(power.State() == IAdapter::PeripheryState::initialized);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) != 0);
}


// Without the PWR clock the register writes are lost, so the call returns notReady with the state and the registers as they were.
// The wakeup pin the adapter enabled stays on its list, and the next call with the clock on disables it.
void TestRefusedWithoutPwrClock() {
	ResetCase();
	PowerStateProbe power;
	Bind(power);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	EXPECT(power.EnableWakeupPin(PowerAdapterG4::WakeupPin::WKUP1, PowerAdapterG4::Edge::Rising) == ResultStatus::ok);
	simPwrClockEnabled = false;
	PWR_TypeDef before = simPwr;

	EXPECT(power.Deinitialization() == ResultStatus::notReady);
	EXPECT(power.State() == IAdapter::PeripheryState::initialized);
	EXPECT(simPwr.CR2 == before.CR2);
	EXPECT(simPwr.CR3 == before.CR3);

	simPwrClockEnabled = true;
	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT((simPwr.CR3 & LL_PWR_WAKEUP_PIN1) == 0);
	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) == 0);
}


// The hooks run in order around the part's work. A failing before-hook changes nothing: the monitor and the pin stay on, and the
// adapter keeps the pin on its list for a later call.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetCase();
	PowerStateProbe power;
	Bind(power);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	EXPECT(power.EnableWakeupPin(PowerAdapterG4::WakeupPin::WKUP1, PowerAdapterG4::Edge::Rising) == ResultStatus::ok);

	std::vector<int> order;
	power.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	power.afterPeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(3);
		return ResultStatus::ok;
	};
	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);

	ResetCase();
	PowerStateProbe other;
	Bind(other);
	EXPECT(other.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	EXPECT(other.EnableWakeupPin(PowerAdapterG4::WakeupPin::WKUP1, PowerAdapterG4::Edge::Rising) == ResultStatus::ok);
	PWR_TypeDef before = simPwr;
	other.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	EXPECT(other.Deinitialization() == ResultStatus::busy);
	EXPECT(simPwr.CR2 == before.CR2);
	EXPECT(simPwr.CR3 == before.CR3);
	EXPECT(other.State() == IAdapter::PeripheryState::initialized);

	other.beforePeripheryDeinitialization = nullptr;
	EXPECT(other.Deinitialization() == ResultStatus::ok);
	EXPECT((simPwr.CR3 & LL_PWR_WAKEUP_PIN1) == 0);
}


// A never-initialized adapter's destructor leaves the PVD alone. An initialized adapter's destructor stops the monitor.
void TestDestructorDeinitializesInitializedAdapterOnly() {
	ResetCase();
	simPwr.CR2 |= PWR_CR2_PVDE;
	{
		PowerStateProbe never;
	}
	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) != 0);

	{
		PowerStateProbe initialized;
		Bind(initialized);
		EXPECT(initialized.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	}
	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) == 0);
	EXPECT((simPwr.CR1 & PWR_CR1_VOS_Msk) == VoltageScaleField);
}


// A PVD the BSP started, with its EXTI line 16 set up by the BSP, is still on with that line after the adapter is initialized and
// deinitialized.
void TestDeinitializationKeepsPvdTheBspStarted() {
	ResetCase();
	simPwr.CR2 |= PWR_CR2_PVDE;
	simExtiImr |= LL_EXTI_LINE_16;
	simExtiRtsr |= LL_EXTI_LINE_16;
	simExtiFtsr |= LL_EXTI_LINE_16;
	PowerStateProbe power;
	Bind(power);

	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) != 0);
	EXPECT((simExtiImr & LL_EXTI_LINE_16) != 0);
	EXPECT((simExtiRtsr & LL_EXTI_LINE_16) != 0);
	EXPECT((simExtiFtsr & LL_EXTI_LINE_16) != 0);
}


// A PVD that EnableVoltageMonitor() started is stopped by Deinitialization(), together with its EXTI line 16.
void TestDeinitializationStopsPvdTheAdapterStarted() {
	ResetCase();
	PowerStateProbe power;
	Bind(power);
	EXPECT(power.EnableVoltageMonitor(PowerAdapterG4::Threshold::Level2V8) == ResultStatus::ok);
	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) != 0);

	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT((simPwr.CR2 & PWR_CR2_PVDE) == 0);
	EXPECT((simExtiImr & LL_EXTI_LINE_16) == 0);
}


}


int main() {
	TestDeinitializationKeepsVoltageScalingAndBackupProtection();
	TestMonitorStoppedAndOtherExtiLineKept();
	TestWakeupPinsDisabledOnlyWhenAdapterEnabledThem();
	TestOperationsRefusedUntilSetParameters();
	TestRefusedWithoutPwrClock();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestDestructorDeinitializesInitializedAdapterOnly();
	TestDeinitializationKeepsPvdTheBspStarted();
	TestDeinitializationStopsPvdTheAdapterStarted();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPowerDeinitializationG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPowerDeinitializationG4: all checks passed\n");
	return 0;
}
