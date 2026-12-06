#include <VHAL.h>
#include <Stm32F1PowerSim.h>
#include <Adapter/Port/STM32/F1/PowerAdapterF1.h>
#include <cstdio>


// Host tests of the F1 power Deinitialization(). It stops the PVD and its EXTI line 16 only when this adapter started them, and
// it disarms the WKUP pin (EWUP) only when this adapter armed it. A PVD or a pin the BSP enabled stays on. LL_PWR_DeInit is not
// called, because it resets the whole PWR block through RCC.


namespace {


using Power = PowerAdapterF1;


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestPowerDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPowerDeinitializationF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


// Clears the model to reset, with the PWR clock on. DBP is set as the BSP would set it, to check that it stays.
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
	simPwr.CR = PWR_CR_DBP;
}


// The PVD level, the PVD enable and the EXTI line 16 bits, as the BSP would find them.
bool PvdOn() {
	return (simPwr.CR & PWR_CR_PVDE) != 0 && (simExti.IMR & LL_EXTI_LINE_16) != 0;
}


// The adapter starts the PVD on V2.9 and arms the pin. Both are the adapter's own.
void ArmAdapterOwned(Power& power) {
	EXPECT(power.SetParameters(Power::Parameters{}) == ResultStatus::ok);
	EXPECT(power.EnableVoltageMonitor(Power::Threshold::V2_9) == ResultStatus::ok);
	EXPECT(power.EnableWakeupPin(Power::WakeupPin::WKUP1, Power::Edge::Rising) == ResultStatus::ok);
	EXPECT(PvdOn());
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) != 0);
}


// The call stops only what the adapter started: the PVD, its EXTI line and the pin. The level, the backup-domain bit and the
// reset flags stay.
void TestDeinitializationTurnsOffWhatAdapterStarted() {
	ResetWithClock();
	Power power(PWR);
	ArmAdapterOwned(power);
	simRcc.CSR = RCC_CSR_PORRSTF;
	uint32 levelBefore = simPwr.CR & PWR_CR_PLS;

	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT((simPwr.CR & PWR_CR_PVDE) == 0);
	EXPECT((simExti.IMR & LL_EXTI_LINE_16) == 0);
	EXPECT((simExti.RTSR & LL_EXTI_LINE_16) == 0);
	EXPECT((simExti.FTSR & LL_EXTI_LINE_16) == 0);
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) == 0);
	EXPECT((simPwr.CR & PWR_CR_PLS) == levelBefore);
	EXPECT((simPwr.CR & PWR_CR_DBP) != 0);
	EXPECT_EQ(simRcc.CSR, RCC_CSR_PORRSTF);
}


// A PVD and a pin the BSP enabled, with no call of this adapter, stay on through the call.
void TestDeinitializationKeepsBspOwnedPvdAndPin() {
	ResetWithClock();
	simPwr.CR |= PWR_CR_PVDE;
	simExti.IMR |= LL_EXTI_LINE_16;
	simPwr.CSR |= PWR_CSR_EWUP;

	Power power(PWR);
	EXPECT(power.SetParameters(Power::Parameters{}) == ResultStatus::ok);
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT((simPwr.CR & PWR_CR_PVDE) != 0);
	EXPECT((simExti.IMR & LL_EXTI_LINE_16) != 0);
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) != 0);
}


// An adapter that started the PVD and a BSP that armed the pin: only the PVD goes off, and the pin stays armed.
void TestDeinitializationKeepsPinTheAdapterDidNotArm() {
	ResetWithClock();
	simPwr.CSR |= PWR_CSR_EWUP;

	Power power(PWR);
	EXPECT(power.SetParameters(Power::Parameters{}) == ResultStatus::ok);
	EXPECT(power.EnableVoltageMonitor(Power::Threshold::V2_5) == ResultStatus::ok);
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT((simPwr.CR & PWR_CR_PVDE) == 0);
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) != 0);
}


// The before-hook runs first and a failure stops the call with the PVD still on; the after-hook runs once the PVD is off.
void TestHooksRunInOrderAndFailingBeforeChangesNothing() {
	ResetWithClock();
	Power power(PWR);
	ArmAdapterOwned(power);

	int beforeCount = 0;
	int afterCount = 0;
	bool pvdOffInAfter = false;
	ResultStatus beforeResult = ResultStatus::error;

	power.beforePeripheryDeinitialization = [&beforeCount, &beforeResult]() -> ResultStatus {
		beforeCount++;
		return beforeResult;
	};
	power.afterPeripheryDeinitialization = [&afterCount, &pvdOffInAfter]() -> ResultStatus {
		afterCount++;
		pvdOffInAfter = (simPwr.CR & PWR_CR_PVDE) == 0;
		return ResultStatus::ok;
	};

	EXPECT(power.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(beforeCount, 1);
	EXPECT_EQ(afterCount, 0);
	EXPECT(PvdOn());

	beforeResult = ResultStatus::ok;
	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(beforeCount, 2);
	EXPECT_EQ(afterCount, 1);
	EXPECT(pvdOffInAfter);
}


// With the PWR clock off, the register writes are lost, so the call returns notReady and leaves the PVD on.
void TestClockOffChangesNothing() {
	ResetWithClock();
	Power power(PWR);
	ArmAdapterOwned(power);

	simApb1Enabled = 0;
	EXPECT(power.Deinitialization() == ResultStatus::notReady);
	EXPECT(PvdOn());

	simApb1Enabled = LL_APB1_GRP1_PERIPH_PWR;
	EXPECT(power.Deinitialization() == ResultStatus::ok);
	EXPECT(!PvdOn());
}


// After the call, the operations that return a status return noInit and write nothing. The Sleep entry does not reach WFI.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetWithClock();
	Power power(PWR);
	ArmAdapterOwned(power);
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	uint32 crBefore = simPwr.CR;
	uint32 csrBefore = simPwr.CSR;
	uint32 imrBefore = simExti.IMR;

	EXPECT(power.EnterLowPower(Power::Mode::Sleep) == ResultStatus::noInit);
	EXPECT(power.EnterLowPower(Power::Mode::StopMainRegulator) == ResultStatus::noInit);
	EXPECT(power.EnableWakeupPin(Power::WakeupPin::WKUP1, Power::Edge::Rising) == ResultStatus::noInit);
	EXPECT(power.DisableWakeupPin(Power::WakeupPin::WKUP1) == ResultStatus::noInit);
	EXPECT(power.GetWakeupPin().Error() == ResultStatus::noInit);
	EXPECT(power.EnableVoltageMonitor(Power::Threshold::V2_9) == ResultStatus::noInit);
	EXPECT(power.DisableVoltageMonitor() == ResultStatus::noInit);

	EXPECT_EQ(simWfiCount, 0);
	EXPECT_EQ(simPwr.CR, crBefore);
	EXPECT_EQ(simPwr.CSR, csrBefore);
	EXPECT_EQ(simExti.IMR, imrBefore);
}


// SetParameters() brings the adapter back, and the PVD and the pin can be armed again.
void TestSetParametersRestoresOperations() {
	ResetWithClock();
	Power power(PWR);
	ArmAdapterOwned(power);
	EXPECT(power.Deinitialization() == ResultStatus::ok);

	EXPECT(power.SetParameters(Power::Parameters{}) == ResultStatus::ok);
	EXPECT(power.EnableVoltageMonitor(Power::Threshold::V2_9) == ResultStatus::ok);
	EXPECT(power.EnableWakeupPin(Power::WakeupPin::WKUP1, Power::Edge::Rising) == ResultStatus::ok);
	EXPECT(PvdOn());
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) != 0);
}


// The destructor of an initialized adapter stops the PVD it started. An adapter that never started anything leaves the PVD
// the BSP enabled on, and a never-initialized adapter's destructor does nothing.
void TestDestructorStopsOnlyWhatAdapterStarted() {
	ResetWithClock();
	{
		Power power(PWR);
		ArmAdapterOwned(power);
	}
	EXPECT(!PvdOn());
	EXPECT((simPwr.CSR & PWR_CSR_EWUP) == 0);

	simPwr.CR |= PWR_CR_PVDE;
	simExti.IMR |= LL_EXTI_LINE_16;
	{
		Power power(PWR);
		EXPECT(power.SetParameters(Power::Parameters{}) == ResultStatus::ok);
	}
	EXPECT(PvdOn());

	{
		Power neverInitialized(PWR);
	}
	EXPECT(PvdOn());
}


}


int main() {
	TestDeinitializationTurnsOffWhatAdapterStarted();
	TestDeinitializationKeepsBspOwnedPvdAndPin();
	TestDeinitializationKeepsPinTheAdapterDidNotArm();
	TestHooksRunInOrderAndFailingBeforeChangesNothing();
	TestClockOffChangesNothing();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorStopsOnlyWhatAdapterStarted();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPowerDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPowerDeinitializationF1: all checks passed\n");
	return 0;
}
