#include <VHAL.h>
#include <Stm32G4AdcSim.h>
#include <Adapter/Port/STM32/G4/ADCAdapterG4.h>
#include <cstdio>
#include <cstring>
#include <span>


// Host tests of the G4 ADC adapter's Deinitialization(): the instance is reset alone, the conversions and the interrupts are
// stopped before the reset, the voltage regulator is turned off after the reset, a refused reset returns error and keeps the
// adapter initialized, the hooks run in order, every operation that returns a status refuses with noInit until SetParameters(),
// the injected group is empty afterwards, and the destructor deinitializes an initialized adapter only. The common registers
// are never reset: the shim declares no LL_ADC_CommonDeInit(), so a call to it does not compile.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDeinitializationG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDeinitializationG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class AdcStateProbe: public ADCAdapterG4 {
public:
	AdcStateProbe(ADC_TypeDef *adc): ADCAdapterG4(adc) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


ADCAdapterG4::Parameters ConfiguredParameters() {
	ADCAdapterG4::Parameters value;
	value.resolution = ADCAdapterG4::Resolution::B12;
	return value;
}


void ResetSimulation() {
	simAdcDeInitCalls.clear();
	simAdcRegulatorDisableCalls.clear();
	simAdcDeInitFails = false;
}


bool SameRegisters(const ADC_TypeDef &left, const ADC_TypeDef &right) {
	return std::memcmp(&left, &right, sizeof(ADC_TypeDef)) == 0;
}


// The reset clears the instance it was given and no other. The neighbour keeps its registers.
void TestDeinitializationResetsOnlyOwnInstance() {
	ResetSimulation();
	ADC_TypeDef ownRegisters;
	ADC_TypeDef neighbourRegisters;
	AdcStateProbe adc(&ownRegisters);
	AdcStateProbe neighbour(&neighbourRegisters);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(neighbour.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	neighbourRegisters.IER = 0x5;
	neighbourRegisters.CFGR = 0x123;
	ADC_TypeDef neighbourBefore = neighbourRegisters;
	simAdcDeInitCalls.clear();

	EXPECT(adc.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simAdcDeInitCalls.size(), 1);
	EXPECT(simAdcDeInitCalls.size() == 1 && simAdcDeInitCalls[0] == &ownRegisters);
	EXPECT(SameRegisters(neighbourRegisters, neighbourBefore));
	EXPECT(adc.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(neighbour.State() == IAdapter::PeripheryState::initialized);
}


// The adapter stays initialized when the reset is refused: the call returns error, the after-hook does not run, and a retry
// after the refusal succeeds and runs the after-hook once.
void TestRefusedResetReturnsErrorAndKeepsState() {
	ResetSimulation();
	ADC_TypeDef registers;
	AdcStateProbe adc(&registers);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	int afterCount = 0;
	adc.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	simAdcDeInitFails = true;

	EXPECT(adc.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(adc.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(simAdcDeInitCalls.size(), 1);
	EXPECT_EQ(simAdcRegulatorDisableCalls.size(), 0);

	simAdcDeInitFails = false;
	EXPECT(adc.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(afterCount, 1);
	EXPECT(adc.State() == IAdapter::PeripheryState::deinitialized);
}


// The conversions and the interrupts are stopped before the reset is requested, through AbortAll(), which covers the regular,
// injected, watchdog, sampling and configuration-ready interrupts. The refused reset leaves the stop in effect, so the enables
// of those interrupts are clear afterwards.
void TestRunningInterruptsAreStoppedBeforeReset() {
	ResetSimulation();
	ADC_TypeDef registers;
	AdcStateProbe adc(&registers);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	registers.IER = ADC_IER_EOCIE | ADC_IER_OVRIE | ADC_IER_JEOSIE | ADC_IER_AWD1IE | ADC_IER_EOSMPIE;
	simAdcDeInitFails = true;

	EXPECT(adc.Deinitialization() == ResultStatus::error);
	EXPECT((registers.IER & (ADC_IER_EOCIE | ADC_IER_OVRIE | ADC_IER_JEOSIE | ADC_IER_AWD1IE | ADC_IER_EOSMPIE)) == 0);
	simAdcDeInitFails = false;
}


// The before-hook runs first, the reset second and the after-hook last. A failing before-hook changes nothing.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetSimulation();
	ADC_TypeDef registers;
	AdcStateProbe adc(&registers);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	size_t callsSeenByBefore = 42;
	size_t callsSeenByAfter = 42;
	adc.beforePeripheryDeinitialization = [&callsSeenByBefore] () -> ResultStatus {
		callsSeenByBefore = simAdcDeInitCalls.size();
		return ResultStatus::ok;
	};
	adc.afterPeripheryDeinitialization = [&callsSeenByAfter] () -> ResultStatus {
		callsSeenByAfter = simAdcDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(adc.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(callsSeenByBefore, 0);
	EXPECT_EQ(callsSeenByAfter, 1);

	ResetSimulation();
	ADC_TypeDef otherRegisters;
	AdcStateProbe other(&otherRegisters);
	EXPECT(other.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	other.beforePeripheryDeinitialization = [] () -> ResultStatus {
		return ResultStatus::busy;
	};
	otherRegisters.IER = ADC_IER_EOCIE;
	ADC_TypeDef otherBefore = otherRegisters;

	EXPECT(other.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simAdcDeInitCalls.size(), 0);
	EXPECT(SameRegisters(otherRegisters, otherBefore));
	EXPECT(other.State() == IAdapter::PeripheryState::initialized);
}


// The voltage regulator is turned off once the reset has run, on the instance that was deinitialized.
void TestRegulatorIsTurnedOffAfterReset() {
	ResetSimulation();
	ADC_TypeDef registers;
	AdcStateProbe adc(&registers);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	registers.CR |= ADC_CR_ADVREGEN;
	simAdcDeInitCalls.clear();
	simAdcRegulatorDisableCalls.clear();

	EXPECT(adc.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simAdcRegulatorDisableCalls.size(), 1);
	EXPECT(simAdcRegulatorDisableCalls.size() == 1 && simAdcRegulatorDisableCalls[0].instance == &registers);
	EXPECT(simAdcRegulatorDisableCalls.size() == 1 && simAdcRegulatorDisableCalls[0].deInitCallsBefore == 1);
	EXPECT((registers.CR & ADC_CR_ADVREGEN) == 0);
}


// After Deinitialization() every operation that returns a status refuses with noInit, and none of them writes the registers.
void TestStatusOperationsRefuseWithNoInitAndWriteNothing() {
	ResetSimulation();
	ADC_TypeDef registers;
	AdcStateProbe adc(&registers);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(adc.Deinitialization() == ResultStatus::ok);
	ADC_TypeDef before = registers;

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adc.ReadArray(buffer, 1) == ResultStatus::noInit);
	EXPECT(adc.ReadArrayAsync(buffer, 1) == ResultStatus::noInit);
	EXPECT(adc.Read<uint16>().IsErr());
	EXPECT(adc.Read<uint16>().Error() == ResultStatus::noInit);
	EXPECT(adc.ConfigRegularGroup(ADCAdapterG4::RegularParameters(), {}) == ResultStatus::noInit);
	EXPECT(adc.ConfigInjectedGroup({}) == ResultStatus::noInit);
	EXPECT(adc.StartInjected() == ResultStatus::noInit);
	EXPECT(adc.ReadInjected(1).IsErr());
	EXPECT(adc.ReadInjected(1).Error() == ResultStatus::noInit);
	EXPECT(adc.ReadInjectedGroup(std::span<uint16>(buffer, 1)) == ResultStatus::noInit);
	EXPECT(adc.Calibration() == ResultStatus::noInit);
	EXPECT(adc.SetSamplingEvent(true) == ResultStatus::noInit);
	EXPECT(adc.DisableWatchdog(1) == ResultStatus::noInit);

	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.number = 1;
	EXPECT(adc.SetWatchdog(watchdog) == ResultStatus::noInit);

	EXPECT(SameRegisters(registers, before));
}


// A following SetParameters() returns ok, and the operations work again.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetSimulation();
	ADC_TypeDef registers;
	AdcStateProbe adc(&registers);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(adc.Deinitialization() == ResultStatus::ok);

	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(adc.State() == IAdapter::PeripheryState::initialized);
	EXPECT(adc.Calibration() == ResultStatus::ok);

	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.number = 1;
	EXPECT(adc.SetWatchdog(watchdog) == ResultStatus::ok);
}


// The injected group is cleared by the reset. A fresh adapter has none, so StartInjected() refuses after a new SetParameters().
void TestInjectedGroupIsEmptyAfterReset() {
	ResetSimulation();
	ADC_TypeDef registers;
	AdcStateProbe adc(&registers);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	ADCAdapterG4::InjectedParameters injected;
	EXPECT(adc.ConfigInjectedGroup(injected, { ADCAdapterG4::InjecteChannel{ 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adc.StartInjected() == ResultStatus::ok);

	EXPECT(adc.Deinitialization() == ResultStatus::ok);
	EXPECT(adc.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(adc.StartInjected() == ResultStatus::noInit);
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its instance once, and an
// adapter that was deinitialized before its destructor runs is not reset a second time.
void TestDestructorDeinitializesInitializedAdapterOnly() {
	ResetSimulation();
	ADC_TypeDef neverRegisters;
	ADC_TypeDef initializedRegisters;
	ADC_TypeDef deinitializedRegisters;

	{
		AdcStateProbe never(&neverRegisters);
	}
	EXPECT_EQ(simAdcDeInitCalls.size(), 0);

	{
		AdcStateProbe initialized(&initializedRegisters);
		EXPECT(initialized.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	}
	EXPECT_EQ(simAdcDeInitCalls.size(), 1);
	EXPECT(simAdcDeInitCalls.size() == 1 && simAdcDeInitCalls[0] == &initializedRegisters);

	{
		AdcStateProbe deinitialized(&deinitializedRegisters);
		EXPECT(deinitialized.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simAdcDeInitCalls.size(), 2);
}


}


int main() {
	TestDeinitializationResetsOnlyOwnInstance();
	TestRefusedResetReturnsErrorAndKeepsState();
	TestRunningInterruptsAreStoppedBeforeReset();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestRegulatorIsTurnedOffAfterReset();
	TestStatusOperationsRefuseWithNoInitAndWriteNothing();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestInjectedGroupIsEmptyAfterReset();
	TestDestructorDeinitializesInitializedAdapterOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAdcDeinitializationG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestAdcDeinitializationG4: all checks passed\n");
	return 0;
}
