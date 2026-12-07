#include <VHAL.h>
#include <Stm32F4AdcSim.h>
#include <Stm32F4DmaSim.h>
#include <Adapter/Port/STM32/F4/ADCAdapterF4.h>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>


// Host tests of the F4 ADC Deinitialization(). It writes the instance's registers back to their reset values in the order of
// LL_ADC_DeInit, and never writes the common CCR. The register model and the common register object are in shim/Stm32F4AdcSim.h.


namespace {


int failureCount = 0;

ADC_TypeDef regs;
ADC_TypeDef neighbour;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The bits each register holds when the instance is running. Deinitialization clears every bit listed here.
constexpr uint32 srBits = ADC_SR_STRT | ADC_SR_JSTRT | ADC_SR_EOC | ADC_SR_OVR | ADC_SR_JEOC | ADC_SR_AWD;

constexpr uint32 cr1Bits = ADC_CR1_OVRIE | ADC_CR1_RES | ADC_CR1_AWDEN | ADC_CR1_JAWDEN | ADC_CR1_DISCNUM | ADC_CR1_JDISCEN
	| ADC_CR1_DISCEN | ADC_CR1_JAUTO | ADC_CR1_AWDSGL | ADC_CR1_SCAN | ADC_CR1_JEOCIE | ADC_CR1_AWDIE | ADC_CR1_EOCIE
	| ADC_CR1_AWDCH;

constexpr uint32 cr2Bits = ADC_CR2_SWSTART | ADC_CR2_EXTEN | ADC_CR2_EXTSEL | ADC_CR2_JSWSTART | ADC_CR2_JEXTEN | ADC_CR2_JEXTSEL
	| ADC_CR2_ALIGN | ADC_CR2_EOCS | ADC_CR2_DDS | ADC_CR2_DMA | ADC_CR2_CONT | ADC_CR2_ADON;

constexpr uint32 smpr1Bits = ADC_SMPR1_SMP18 | ADC_SMPR1_SMP17 | ADC_SMPR1_SMP16 | ADC_SMPR1_SMP15 | ADC_SMPR1_SMP14
	| ADC_SMPR1_SMP13 | ADC_SMPR1_SMP12 | ADC_SMPR1_SMP11 | ADC_SMPR1_SMP10;

constexpr uint32 smpr2Bits = ADC_SMPR2_SMP9 | ADC_SMPR2_SMP8 | ADC_SMPR2_SMP7 | ADC_SMPR2_SMP6 | ADC_SMPR2_SMP5
	| ADC_SMPR2_SMP4 | ADC_SMPR2_SMP3 | ADC_SMPR2_SMP2 | ADC_SMPR2_SMP1 | ADC_SMPR2_SMP0;

constexpr uint32 sqr1Bits = ADC_SQR1_L | ADC_SQR1_SQ16 | ADC_SQR1_SQ15 | ADC_SQR1_SQ14 | ADC_SQR1_SQ13;

constexpr uint32 sqr2Bits = ADC_SQR2_SQ12 | ADC_SQR2_SQ11 | ADC_SQR2_SQ10 | ADC_SQR2_SQ9 | ADC_SQR2_SQ8 | ADC_SQR2_SQ7;

constexpr uint32 sqr3Bits = ADC_SQR3_SQ6 | ADC_SQR3_SQ5 | ADC_SQR3_SQ4 | ADC_SQR3_SQ3 | ADC_SQR3_SQ2 | ADC_SQR3_SQ1;

constexpr uint32 jsqrBits = ADC_JSQR_JL | ADC_JSQR_JSQ4 | ADC_JSQR_JSQ3 | ADC_JSQR_JSQ2 | ADC_JSQR_JSQ1;

constexpr uint32 commonBitsBefore = ADC_CCR_TSVREFE | ADC_CCR_ADCPRE;


// Every register of the instance holds its listed bits, as a running instance does.
void SetRunningState(ADC_TypeDef &adc) {
	adc.SR = srBits;
	adc.CR1 = cr1Bits;
	adc.CR2 = cr2Bits;
	adc.SMPR1 = smpr1Bits;
	adc.SMPR2 = smpr2Bits;
	adc.JOFR1 = ADC_JOFR1_JOFFSET1;
	adc.JOFR2 = ADC_JOFR2_JOFFSET2;
	adc.JOFR3 = ADC_JOFR3_JOFFSET3;
	adc.JOFR4 = ADC_JOFR4_JOFFSET4;
	adc.HTR = 0;
	adc.LTR = ADC_LTR_LT;
	adc.SQR1 = sqr1Bits;
	adc.SQR2 = sqr2Bits;
	adc.SQR3 = sqr3Bits;
	adc.JSQR = jsqrBits;
}


// The reset values of the instance's registers. The data registers are read-only and have no reset to apply, so they are not checked.
void ExpectInstanceAtReset(const ADC_TypeDef &adc) {
	EXPECT(adc.SR == 0);
	EXPECT(adc.CR1 == 0);
	EXPECT(adc.CR2 == 0);
	EXPECT(adc.SMPR1 == 0);
	EXPECT(adc.SMPR2 == 0);
	EXPECT(adc.JOFR1 == 0);
	EXPECT(adc.JOFR2 == 0);
	EXPECT(adc.JOFR3 == 0);
	EXPECT(adc.JOFR4 == 0);
	EXPECT(adc.HTR == ADC_HTR_HT);
	EXPECT(adc.LTR == 0);
	EXPECT(adc.SQR1 == 0);
	EXPECT(adc.SQR2 == 0);
	EXPECT(adc.SQR3 == 0);
	EXPECT(adc.JSQR == 0);
}


bool SameRegisters(const ADC_TypeDef &left, const ADC_TypeDef &right) {
	return std::memcmp(&left, &right, sizeof(ADC_TypeDef)) == 0;
}


// The instance and the common registers are as the test sets them, and the second instance is empty.
void ResetShim() {
	regs = ADC_TypeDef{};
	neighbour = ADC_TypeDef{};
	simAdcCommon.CCR = commonBitsBefore;
	simConversionCompletes = true;
}


// After the call, the instance's registers are at reset, and CCR still holds TSVREFE and ADCPRE: the common registers are shared.
void TestInstanceRegistersReturnToReset() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	SetRunningState(regs);

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	ExpectInstanceAtReset(regs);
}


// CCR holds TSVREFE before the call, and the call leaves all of CCR as it was.
void TestCommonRegisterIsUnchanged() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	SetRunningState(regs);
	EXPECT((simAdcCommon.CCR & ADC_CCR_TSVREFE) != 0);

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(simAdcCommon.CCR == commonBitsBefore);
}


// A second ADC instance keeps every register it had, so the reset reaches only the adapter's own instance.
void TestSecondInstanceIsUntouched() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	SetRunningState(regs);
	SetRunningState(neighbour);
	ADC_TypeDef neighbourBefore = neighbour;

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(SameRegisters(neighbour, neighbourBefore));
}


// A running conversion and a running injected group are ended, and the cached state is that of a fresh adapter: the
// injected length is zero, so StartInjected is refused until a new group is configured.
void TestRunningGroupsEndAndCachedStateResets() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 0 }, { 2, 0 } }) == ResultStatus::ok);

	simConversionCompletes = false;
	uint16 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 2) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((regs.CR1 & ADC_CR1_EOCIE) != 0);
	EXPECT((regs.CR1 & ADC_CR1_JEOCIE) != 0);

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT((regs.CR1 & (ADC_CR1_EOCIE | ADC_CR1_JEOCIE)) == 0);

	simConversionCompletes = true;
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	regs.DR = 0x123;
	uint16 value = 0;
	EXPECT(adapter.ReadArray(&value) == ResultStatus::ok);
	EXPECT(value == 0x123);
	EXPECT(adapter.StartInjected() == ResultStatus::noInit);
}


// The before-hook runs first, with the instance still running. The after-hook runs last, with the registers at reset, and the
// operations already refused.
void TestHooksRunInOrderAroundThePortPart() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	SetRunningState(regs);

	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		std::vector<int> order;
		bool enabledAtBefore = false;
		uint32 cr2AtAfter = 1;
		ResultStatus probeAtAfter = ResultStatus::ok;
	};
	HookTrail trail;
	std::vector<int>& order = trail.order;
	bool& enabledAtBefore = trail.enabledAtBefore;
	uint32& cr2AtAfter = trail.cr2AtAfter;
	ResultStatus& probeAtAfter = trail.probeAtAfter;

	adapter.beforePeripheryDeinitialization = [&trail]() -> ResultStatus {
		trail.order.push_back(1);
		trail.enabledAtBefore = (regs.CR2 & ADC_CR2_ADON) != 0;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&trail, &adapter]() -> ResultStatus {
		trail.order.push_back(3);
		trail.cr2AtAfter = regs.CR2;
		trail.probeAtAfter = adapter.Calibration();
		return ResultStatus::ok;
	};

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(enabledAtBefore);
	EXPECT(cr2AtAfter == 0);
	EXPECT(probeAtAfter == ResultStatus::noInit);
}


// A before-hook that fails changes nothing: the status comes back, the registers and CCR keep their values, the after-hook does
// not run, and the instance still converts.
void TestFailingBeforeHookChangesNothing() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	SetRunningState(regs);
	ADC_TypeDef before = regs;

	int afterCount = 0;
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	adapter.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT(SameRegisters(regs, before));
	EXPECT(simAdcCommon.CCR == commonBitsBefore);
	EXPECT(afterCount == 0);

	regs.DR = 0x77;
	uint16 value = 0;
	EXPECT(adapter.ReadArray(&value) == ResultStatus::ok);
	EXPECT(value == 0x77);
}


// When the after-hook fails, the status comes back, but the instance is already off: its registers are at reset and it refuses.
void TestFailingAfterHookKeepsInstanceOff() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	SetRunningState(regs);

	adapter.afterPeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	EXPECT(adapter.Deinitialization() == ResultStatus::error);
	ExpectInstanceAtReset(regs);
	EXPECT(adapter.Calibration() == ResultStatus::noInit);
}


// Every operation that returns a status is refused after the call, and SetParameters() brings each one back.
void TestOperationsRefusedUntilSetParameters() {
	ResetShim();
	ADCAdapterF4 adapter(&regs);
	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	uint16 out[4] = { 0, 0, 0, 0 };
	uint16 value = 0;
	EXPECT(adapter.Calibration() == ResultStatus::noInit);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::noInit);
	EXPECT(adapter.StartInjected() == ResultStatus::noInit);
	EXPECT(adapter.ReadInjected(1).Error() == ResultStatus::noInit);
	EXPECT(adapter.ReadInjectedGroup(std::span<uint16>(out)) == ResultStatus::noInit);
	EXPECT(adapter.SetWatchdog(ADCAdapterF4::WatchdogParameters{}) == ResultStatus::noInit);
	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::noInit);
	EXPECT(adapter.ReadArray(&value) == ResultStatus::noInit);

	EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(adapter.Calibration() == ResultStatus::notSupported);
	EXPECT(adapter.SetWatchdog(ADCAdapterF4::WatchdogParameters{}) == ResultStatus::ok);
	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::ok);
	regs.DR = 0x55;
	EXPECT(adapter.ReadArray(&value) == ResultStatus::ok);
	EXPECT(value == 0x55);
}


// A destructor of an initialized adapter turns its instance off. A never-initialized adapter's destructor leaves its instance alone.
void TestDestructorTurnsOwnInstanceOffOnlyWhenInitialized() {
	ResetShim();
	{
		ADCAdapterF4 adapter(&regs);
		EXPECT(adapter.SetParameters(ADCAdapterF4::Parameters{}) == ResultStatus::ok);
		SetRunningState(regs);
	}
	ExpectInstanceAtReset(regs);
	EXPECT(simAdcCommon.CCR == commonBitsBefore);

	SetRunningState(neighbour);
	ADC_TypeDef neighbourBefore = neighbour;
	{
		ADCAdapterF4 neverInitialized(&neighbour);
	}
	EXPECT(SameRegisters(neighbour, neighbourBefore));
}


}


int main() {
	TestInstanceRegistersReturnToReset();
	TestCommonRegisterIsUnchanged();
	TestSecondInstanceIsUntouched();
	TestRunningGroupsEndAndCachedStateResets();
	TestHooksRunInOrderAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestFailingAfterHookKeepsInstanceOff();
	TestOperationsRefusedUntilSetParameters();
	TestDestructorTurnsOwnInstanceOffOnlyWhenInitialized();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAdcDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestAdcDeinitializationF4: all checks passed\n");
	return 0;
}
