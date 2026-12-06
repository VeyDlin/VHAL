#include <VHAL.h>
#include <Stm32F1AdcSim.h>
#include <Adapter/Port/STM32/F1/ADCAdapterF1.h>
#include <cstdio>


// Host tests for the F1 ADC adapter (RM0008 section 11). The register model is in shim/Stm32F1AdcSim.h. The tests check the
// register writes the adapter makes, the sampling table, the calibration, the two read paths and the watchdog, and the
// refusals of what the F1 does not have: other resolutions, channels above 17, watchdogs 2 and 3, and the sampling event.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


void ResetCase() {
	simAdc1 = ADC_TypeDef();
	simAdc2 = ADC_TypeDef();
	simCalibrationStalls = false;
	simExternalEventAfterFlagReads = 0;
}


// A regular group on an external trigger (a timer edge in EXTSEL, RM0008 Table 67), so no software start is issued.
ADCAdapterF1::RegularParameters ExternalRegular() {
	ADCAdapterF1::RegularParameters regular;
	regular.triggerSource = ADCAdapterF1::TriggerSource::Timer1Channel1;
	return regular;
}


// The 12-bit parameters are the only ones the F1 has. The software trigger of the regular group is the common start.
ADCAdapterF1::RegularParameters SoftwareRegular() {
	ADCAdapterF1::RegularParameters regular;
	regular.triggerSource = ADCAdapterF1::TriggerSource::Software;
	return regular;
}


void TestResolutionOtherThanTwelveIsRefused() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::Parameters parameters;
	parameters.resolution = ADCAdapterF1::Resolution::B10;

	EXPECT(adapter.SetParameters(parameters) == ResultStatus::invalidParameter);
}


void TestDefaultParametersSetScanAndRightAlignment() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT((simAdc1.CR1 & ADC_CR1_SCAN) == ADC_CR1_SCAN);
	EXPECT((simAdc1.CR2 & ADC_CR2_ALIGN) == 0U);
}


void TestLeftAlignmentSetsAlignBit() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::Parameters parameters;
	parameters.dataAlignment = ADCAdapterF1::DataAlignment::Left;

	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_ALIGN) == ADC_CR2_ALIGN);
}


void TestDisabledScanClearsScanBit() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::Parameters parameters;
	parameters.scanMode = ADCAdapterF1::ScanMode::Disable;

	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT((simAdc1.CR1 & ADC_CR1_SCAN) == 0U);
}


// Calibration resets the calibration registers, then calibrates; the part clears each bit when its work is done (RM0008 11.4).
void TestCalibrationCompletesAndLeavesAdcOn() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.Calibration() == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) == ADC_CR2_ADON);
	EXPECT((simAdc1.CR2 & (ADC_CR2_CAL | ADC_CR2_RSTCAL)) == 0U);
}


// With the bits held set, the wait for the reset of the calibration registers ends by its timeout.
void TestCalibrationStallTimesOut() {
	ResetCase();
	simCalibrationStalls = true;
	ADCAdapterF1 adapter(&simAdc1);
	adapter.SetTimeout(3);

	EXPECT(adapter.Calibration() == ResultStatus::timeout);
	simCalibrationStalls = false;
}


// Three channels give a sequence length of three (SQR1.L = 2), and the ranks sit five bits apart in SQR3 (RM0008 11.12.9 and 11.12.11).
void TestRegularGroupWritesLengthAndRanks() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 0 }, { 5, 0 }, { 7, 0 } }) == ResultStatus::ok);
	EXPECT((simAdc1.SQR1 & ADC_SQR1_L) == LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS);
	EXPECT((simAdc1.SQR3 & 0x1FU) == 3U);
	EXPECT(((simAdc1.SQR3 >> 5U) & 0x1FU) == 5U);
	EXPECT(((simAdc1.SQR3 >> 10U) & 0x1FU) == 7U);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTSEL) == LL_ADC_REG_TRIG_SOFTWARE);
}


// A sampling time of 1000 ns is not met by 965 ns, so the next entry is taken: 28.5 cycles, field 3, for channel 3 in SMPR2.
void TestSamplingTimeRoundsUpToTableEntry() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 1000 } }) == ResultStatus::ok);
	EXPECT(((simAdc1.SMPR2 >> 9U) & 0x7U) == LL_ADC_SAMPLINGTIME_28CYCLES_5);
}


// Channels 10 to 17 are in SMPR1, three bits each. A zero time takes the shortest entry, which is field 0.
void TestShortestSamplingTimeOnChannelTen() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	simAdc1.SMPR1 = 0x7U;

	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 10, 0 } }) == ResultStatus::ok);
	EXPECT((simAdc1.SMPR1 & 0x7U) == LL_ADC_SAMPLINGTIME_1CYCLE_5);
}


// 5000 ns is not met by 3965 ns, so 71.5 cycles (field 6) is taken for channel 12, at bit 6 of SMPR1.
void TestSamplingTimeOnChannelTwelveInSmpr1() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 12, 5000 } }) == ResultStatus::ok);
	EXPECT(((simAdc1.SMPR1 >> 6U) & 0x7U) == LL_ADC_SAMPLINGTIME_71CYCLES_5);
}


// The F1 has channels 0 to 17 only, so channel 18 of the F4 is refused.
void TestChannelAboveSeventeenIsRefused() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 18, 0 } }) == ResultStatus::invalidParameter);
}


void TestBlockingReadRefusesSizeBelowOneResult() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	uint8 buffer[1] = { 0 };

	EXPECT(adapter.ReadArray<uint8>(buffer, 1) == ResultStatus::invalidParameter);
}


// A software start converts the group. The 12-bit result is returned low byte first, and the end flag is cleared by the read.
void TestBlockingReadReturnsTwelveBitResult() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 0 } }) == ResultStatus::ok);
	simAdc1.DR = 0x1ABCU;

	uint16 value = 0;
	EXPECT(adapter.ReadArray<uint16>(&value, 1) == ResultStatus::ok);
	EXPECT(value == 0x0ABCU);
	EXPECT((simAdc1.SR & ADC_SR_EOS) == 0U);
}


// With an external trigger nothing starts the conversion in the model, so the read ends by its timeout.
void TestBlockingReadTimesOutWithoutConversion() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::RegularParameters regular;
	regular.triggerSource = ADCAdapterF1::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);
	adapter.SetTimeout(2);

	uint16 value = 0;
	EXPECT(adapter.ReadArray<uint16>(&value, 1) == ResultStatus::timeout);
}


void TestAsyncReadRefusesSizeBelowOneResult() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	uint8 buffer[1] = { 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 1) == ResultStatus::invalidParameter);
}


// The async read enables the end-of-conversion interrupt. The handler takes the result into the buffer and calls back.
void TestEndOfConversionInterruptFillsBufferAndCallsBack() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 0 } }) == ResultStatus::ok);
	simAdc1.DR = 0x456U;

	uint16 buffer[1] = { 0 };
	bool called = false;
	ADCAdapterF1::Irq seenIrq = ADCAdapterF1::Irq::Watchdog;
	adapter.onInterrupt = [&](ADCAdapterF1::Irq irqType, uint8) {
		called = true;
		seenIrq = irqType;
	};

	EXPECT(adapter.ReadArrayAsync<uint16>(buffer, 1) == ResultStatus::ok);
	adapter.IrqHandler();

	EXPECT(called);
	EXPECT(seenIrq == ADCAdapterF1::Irq::Conversion);
	EXPECT(buffer[0] == 0x456U);
}


void TestAbortRegularDisablesEndOfConversionInterrupt() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 0 } }) == ResultStatus::ok);

	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync<uint16>(buffer, 1) == ResultStatus::ok);
	adapter.AbortRegular();

	EXPECT(LL_ADC_IsEnabledIT_EOS(&simAdc1) == 0U);
	EXPECT(adapter.ReadArrayAsync<uint16>(buffer, 1) == ResultStatus::ok);
}


void TestWatchdogWritesThresholdsChannelAndInterruptEnable() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::WatchdogParameters watchdog;
	watchdog.channel = 5;
	watchdog.low = 100;
	watchdog.high = 3000;

	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT(simAdc1.HTR == 3000U);
	EXPECT(simAdc1.LTR == 100U);
	EXPECT((simAdc1.CR1 & ADC_CR1_AWDEN) == ADC_CR1_AWDEN);
	EXPECT((simAdc1.CR1 & ADC_CR1_AWDSGL) == ADC_CR1_AWDSGL);
	EXPECT((simAdc1.CR1 & ADC_CR1_AWDCH) == 5U);
	EXPECT((simAdc1.CR1 & ADC_CR1_AWDIE) == ADC_CR1_AWDIE);
}


void TestWatchdogOverAllChannelsClearsSingleChannelSelect() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::WatchdogParameters watchdog;
	watchdog.allChannels = true;

	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT((simAdc1.CR1 & ADC_CR1_AWDEN) == ADC_CR1_AWDEN);
	EXPECT((simAdc1.CR1 & ADC_CR1_AWDSGL) == 0U);
}


void TestWatchdogChannelAboveSeventeenIsRefused() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::WatchdogParameters watchdog;
	watchdog.channel = 18;

	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::invalidParameter);
}


void TestWatchdogNumberTwoIsRefused() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::WatchdogParameters watchdog;
	watchdog.number = 2;

	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::invalidParameter);
}


// The F1 has no end-of-sampling interrupt or flag (RM0008 11.11 and 11.12.1), so the event is refused.
void TestSamplingEventIsRefused() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::notSupported);
}


// Two injected channels give a length of two (JL = 1), and they fill the last two slots: rank 3 at bit 10 and rank 4 at bit 15.
void TestInjectedGroupWritesLengthAndRanks() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.ConfigInjectedGroup({ { 2, 0 }, { 4, 0 } }) == ResultStatus::ok);
	EXPECT((simAdc1.JSQR & ADC_JSQR_JL) == LL_ADC_INJ_SEQ_SCAN_ENABLE_2RANKS);
	EXPECT(((simAdc1.JSQR >> 10U) & 0x1FU) == 2U);
	EXPECT(((simAdc1.JSQR >> 15U) & 0x1FU) == 4U);
}


void TestInjectedExternalTriggerArmsEdge() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::InjectedParameters injected;
	injected.triggerSource = ADCAdapterF1::InjectedTriggerSource::Timer1Trigger;

	EXPECT(adapter.ConfigInjectedGroup(injected, { { 2, 0 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_JEXTTRIG) == ADC_CR2_JEXTTRIG);
	EXPECT((simAdc1.CR2 & ADC_CR2_JEXTSEL) == LL_ADC_INJ_TRIG_EXT_TIM1_TRGO);
	EXPECT(LL_ADC_IsEnabledIT_JEOS(&simAdc1) == 1U);
}


void TestInjectedSoftwareStartSetsJswstart() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::InjectedParameters injected;
	injected.triggerSource = ADCAdapterF1::InjectedTriggerSource::Software;

	EXPECT(adapter.ConfigInjectedGroup(injected, { { 2, 0 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_JSWSTART) == ADC_CR2_JSWSTART);
}


void TestStartInjectedWithoutGroupIsNoInit() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.StartInjected() == ResultStatus::noInit);
}


void TestReadInjectedRankOutOfRangeIsRefused() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);

	EXPECT(adapter.ReadInjected(5).IsErr());
}


// Deinitialization resets the instance's own registers, and leaves DUALMOD and TSVREFE, which the two ADCs share, and the other
// instance alone.
void TestDeinitializationResetsItsRegistersAndKeepsTheSharedBits() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1 neighbour(&simAdc2);
	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT(neighbour.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);

	simAdc1.CR1 |= ADC_CR1_DUALMOD;
	simAdc1.CR2 |= ADC_CR2_TSVREFE;
	simAdc1.SMPR1 = 0x00FFFFFFU;
	simAdc1.SQR3 = 0x3FFFFFFFU;
	simAdc1.JSQR = 0x003FFFFFU;
	simAdc1.LTR = 0x123;
	simAdc1.JOFR1 = 0x7FF;
	uint32 neighbourCr1 = simAdc2.CR1;

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	EXPECT(simAdc1.CR1 == ADC_CR1_DUALMOD);
	EXPECT((simAdc1.CR2 & ADC_CR2_TSVREFE) != 0);
	EXPECT((simAdc1.CR2 & ~ADC_CR2_TSVREFE) == 0);
	EXPECT(simAdc1.SMPR1 == 0);
	EXPECT(simAdc1.SQR3 == 0);
	EXPECT(simAdc1.JSQR == 0);
	EXPECT(simAdc1.LTR == 0);
	EXPECT(simAdc1.HTR == ADC_HTR_HT);
	EXPECT(simAdc1.JOFR1 == 0);

	EXPECT(simAdc2.CR1 == neighbourCr1);
}


// A running instance is disabled by the deinitialization, and the shared enable of the temperature sensor stays on.
void TestDeinitializationDisablesARunningInstance() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT(adapter.Calibration() == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0);
	simAdc1.CR2 |= ADC_CR2_TSVREFE;

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) == 0);
	EXPECT((simAdc1.CR2 & ADC_CR2_TSVREFE) != 0);
}


// Every operation the port checks returns noInit after the deinitialization, with no write, and works again after SetParameters.
void TestDeinitializedAdapterRefusesCheckedOperationsUntilSetParameters() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	uint32 cr1Before = simAdc1.CR1;
	uint32 cr2Before = simAdc1.CR2;
	ADCAdapterF1::WatchdogParameters watchdog;
	Result<uint16> injectedValue = adapter.ReadInjected(1);
	uint16 injectedValues[2] = { 0, 0 };

	EXPECT(adapter.Calibration() == ResultStatus::noInit);
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::noInit);
	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::noInit);
	EXPECT(adapter.StartInjected() == ResultStatus::noInit);
	EXPECT(injectedValue.IsErr() && injectedValue.Error() == ResultStatus::noInit);
	EXPECT(adapter.ReadInjectedGroup(std::span<uint16>(injectedValues, 2)) == ResultStatus::noInit);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::noInit);
	EXPECT(simAdc1.CR1 == cr1Before);
	EXPECT(simAdc1.CR2 == cr2Before);

	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT(adapter.Calibration() == ResultStatus::ok);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::notSupported);
}


// The hooks run in order: before, the port's part, then the after-hook, which sees the adapter already deinitialized. A failing
// before-hook changes nothing.
void TestHooksRunInOrderAndAFailingBeforeHookChangesNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	simAdc1.CR1 |= ADC_CR1_SCAN;

	adapter.beforePeripheryDeinitialization = []() { return ResultStatus::busy; };
	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT((simAdc1.CR1 & ADC_CR1_SCAN) != 0);

	uint32 trace = 0;
	adapter.beforePeripheryDeinitialization = [&trace]() {
		trace = (simAdc1.CR1 & ADC_CR1_SCAN) != 0 ? 1 : 9;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&trace, &adapter]() {
		trace = (adapter.Calibration() == ResultStatus::noInit && (simAdc1.CR1 & ADC_CR1_SCAN) == 0) ? 2 : 8;
		return ResultStatus::ok;
	};
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(trace == 2);
}


// A failing after-hook is reported, but the instance is already off and the adapter is deinitialized.
void TestFailingAfterHookIsReportedAfterTheReset() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	adapter.afterPeripheryDeinitialization = []() { return ResultStatus::error; };

	EXPECT(adapter.Deinitialization() == ResultStatus::error);
	EXPECT(adapter.Calibration() == ResultStatus::noInit);
}


// A never-initialized adapter writes nothing when it is destroyed. An initialized one is deinitialized by its destructor, and a
// deinitialized one is not deinitialized again.
void TestDestructorDeinitializesOnlyAnInitializedAdapter() {
	ResetCase();

	{
		ADCAdapterF1 idle(&simAdc1);
		simAdc1.CR1 |= ADC_CR1_SCAN;
	}
	EXPECT((simAdc1.CR1 & ADC_CR1_SCAN) != 0);

	{
		ADCAdapterF1 adapter(&simAdc1);
		EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	}
	EXPECT((simAdc1.CR1 & ADC_CR1_SCAN) == 0);

	{
		ADCAdapterF1 adapter(&simAdc1);
		EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
		EXPECT(adapter.Deinitialization() == ResultStatus::ok);
		simAdc1.CR1 |= ADC_CR1_SCAN;
	}
	EXPECT((simAdc1.CR1 & ADC_CR1_SCAN) != 0);
}


// Configures the regular group, sets the parameters and reads once, so the ADC is on (RM0008 11.3.1). The start counter is cleared
// after the read, so a test counts only the writes it makes itself.
void TurnOnRegularGroup(ADCAdapterF1 &adapter) {
	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 0 } }) == ResultStatus::ok);
	simAdc1.DR = 0x0ABCU;

	uint16 value = 0;
	EXPECT(adapter.ReadArray<uint16>(&value, 1) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0U);
	simRegularStartsFromAdonWrite = 0;
}


// RM0008 11.12.3, ADON: a write that keeps ADON at 1 and changes no other bit starts a regular conversion. Reconfiguring a running
// ADC with the parameters it already has must not write CR2 in a way that changes nothing.
void TestSameRegularGroupOnRunningAdcStartsNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	TurnOnRegularGroup(adapter);

	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 0 } }) == ResultStatus::ok);
	EXPECT(simRegularStartsFromAdonWrite == 0U);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0U);
}


void TestSameParametersOnRunningAdcStartNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	TurnOnRegularGroup(adapter);

	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT(simRegularStartsFromAdonWrite == 0U);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0U);
}


// Changed parameters change CR2 bits other than ADON, so they start nothing, and the new values are held.
void TestChangedParametersOnRunningAdcStartNothingAndHoldTheNewValues() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	TurnOnRegularGroup(adapter);

	ADCAdapterF1::RegularParameters regular;
	regular.triggerSource = ADCAdapterF1::TriggerSource::Timer1Channel1;
	regular.continuousMode = ADCAdapterF1::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTSEL) == LL_ADC_REG_TRIG_EXT_TIM1_CH1);
	EXPECT((simAdc1.CR2 & ADC_CR2_CONT) == ADC_CR2_CONT);

	ADCAdapterF1::Parameters parameters;
	parameters.dataAlignment = ADCAdapterF1::DataAlignment::Left;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_ALIGN) == ADC_CR2_ALIGN);

	EXPECT(simRegularStartsFromAdonWrite == 0U);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0U);
}


void TestSameInjectedGroupOnRunningAdcStartsNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::InjectedParameters injected;
	injected.triggerSource = ADCAdapterF1::InjectedTriggerSource::Software;
	EXPECT(adapter.ConfigInjectedGroup(injected, { { 2, 0 } }) == ResultStatus::ok);

	uint16 value[1] = { 0 };
	EXPECT(adapter.ReadInjectedGroup(value) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0U);

	simRegularStartsFromAdonWrite = 0;
	EXPECT(adapter.ConfigInjectedGroup(injected, { { 2, 0 } }) == ResultStatus::ok);
	EXPECT(simRegularStartsFromAdonWrite == 0U);
	EXPECT((simAdc1.CR2 & ADC_CR2_JEXTSEL) == LL_ADC_INJ_TRIG_SOFTWARE);
}


// The external injected trigger is armed by its edge bit. Arming it again writes that bit with no change, which on a running ADC
// starts a conversion (RM0008 11.12.3, ADON).
void TestRearmingArmedInjectedTriggerOnRunningAdcStartsNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	ADCAdapterF1::InjectedParameters injected;
	injected.triggerSource = ADCAdapterF1::InjectedTriggerSource::Timer1Trigger;
	EXPECT(adapter.ConfigInjectedGroup(injected, { { 2, 0 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_JEXTTRIG) != 0U);

	simRegularStartsFromAdonWrite = 0;
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT(simRegularStartsFromAdonWrite == 0U);
}


void TestCalibrationOnRunningAdcStartsNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	TurnOnRegularGroup(adapter);

	EXPECT(adapter.Calibration() == ResultStatus::ok);
	EXPECT(simRegularStartsFromAdonWrite == 0U);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0U);
}


// Stopping a running ADC sets the software triggers, which are already set here, and then clears ADON. No write may start a conversion.
void TestDeinitializationOfRunningAdcStartsNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	TurnOnRegularGroup(adapter);

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(simRegularStartsFromAdonWrite == 0U);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) == 0U);
}


// RM0008 11.12.3, EXTTRIG: an external regular trigger is armed when the read starts, so its event converts. The asynchronous read
// is completed by the event, and the end of the group clears EXTTRIG, so no later event converts for nobody.
void TestAsyncExternalTriggerReadArmsExtTrigAndEventCompletes() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(ExternalRegular(), { { 3, 0 } }) == ResultStatus::ok);

	uint16 buffer[1] = { 0 };
	bool called = false;
	ADCAdapterF1::Irq seenIrq = ADCAdapterF1::Irq::Watchdog;
	adapter.onInterrupt = [&](ADCAdapterF1::Irq irqType, uint8) {
		called = true;
		seenIrq = irqType;
	};

	EXPECT(adapter.ReadArrayAsync<uint16>(buffer, 1) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == ADC_CR2_EXTTRIG);
	EXPECT(!called);

	EXPECT(SimRegularTriggerEvent(&simAdc1, 0x456U));
	adapter.IrqHandler();

	EXPECT(called);
	EXPECT(seenIrq == ADCAdapterF1::Irq::Conversion);
	EXPECT(buffer[0] == 0x456U);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
	EXPECT(!SimRegularTriggerEvent(&simAdc1, 0x789U));
}


// AbortRegular clears EXTTRIG that the read armed, so an event after the abort converts nothing.
void TestAbortRegularClearsExtTrig() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(ExternalRegular(), { { 3, 0 } }) == ResultStatus::ok);

	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync<uint16>(buffer, 1) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == ADC_CR2_EXTTRIG);

	adapter.AbortRegular();
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
	EXPECT(!SimRegularTriggerEvent(&simAdc1, 0x456U));
}


// A blocking read with an external trigger is armed while it waits. A trigger event that arrives during the wait completes it, and
// EXTTRIG is clear once the read returns.
void TestBlockingExternalTriggerReadCompletesOnEventAndDisarms() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(ExternalRegular(), { { 3, 0 } }) == ResultStatus::ok);

	simExternalEventAfterFlagReads = 3;
	simExternalEventValue = 0x0ABCU;
	uint16 value = 0;
	EXPECT(adapter.ReadArray<uint16>(&value, 1) == ResultStatus::ok);
	EXPECT(value == 0x0ABCU);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
}


// A blocking read with an external trigger that gets no event ends by its timeout, and it still clears EXTTRIG.
void TestBlockingExternalTriggerReadDisarmsAfterTimeout() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(ExternalRegular(), { { 3, 0 } }) == ResultStatus::ok);
	adapter.SetTimeout(2);

	uint16 value = 0;
	EXPECT(adapter.ReadArray<uint16>(&value, 1) == ResultStatus::timeout);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
}


// Arming EXTTRIG on a running ADC changes no bit but EXTTRIG, so it starts nothing (RM0008 11.12.3, ADON).
void TestExternalTriggerReadOnRunningAdcStartsNothing() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.SetParameters(ADCAdapterF1::Parameters()) == ResultStatus::ok);
	EXPECT(adapter.Calibration() == ResultStatus::ok);
	EXPECT(adapter.ConfigRegularGroup(ExternalRegular(), { { 3, 0 } }) == ResultStatus::ok);
	simRegularStartsFromAdonWrite = 0;

	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync<uint16>(buffer, 1) == ResultStatus::ok);
	EXPECT(SimRegularTriggerEvent(&simAdc1, 0x456U));
	adapter.IrqHandler();

	EXPECT(simRegularStartsFromAdonWrite == 0U);
	EXPECT((simAdc1.CR2 & ADC_CR2_ADON) != 0U);
}
}


// Reconfiguring the regular group to an external source clears an EXTTRIG left set by an earlier read (RM0008 11.12.3). The leftover
// here is set by hand on a software group, the way a software read would leave it.
void TestReconfigureToExternalClearsLeftoverExternalTrigger() {
	ResetCase();
	ADCAdapterF1 adapter(&simAdc1);
	EXPECT(adapter.ConfigRegularGroup(SoftwareRegular(), { { 3, 0 } }) == ResultStatus::ok);
	simAdc1.CR2 |= ADC_CR2_EXTTRIG;

	EXPECT(adapter.ConfigRegularGroup(ExternalRegular(), { { 3, 0 } }) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
}


int main() {
	TestReconfigureToExternalClearsLeftoverExternalTrigger();
	TestResolutionOtherThanTwelveIsRefused();
	TestDefaultParametersSetScanAndRightAlignment();
	TestLeftAlignmentSetsAlignBit();
	TestDisabledScanClearsScanBit();
	TestCalibrationCompletesAndLeavesAdcOn();
	TestCalibrationStallTimesOut();
	TestRegularGroupWritesLengthAndRanks();
	TestSamplingTimeRoundsUpToTableEntry();
	TestShortestSamplingTimeOnChannelTen();
	TestSamplingTimeOnChannelTwelveInSmpr1();
	TestChannelAboveSeventeenIsRefused();
	TestBlockingReadRefusesSizeBelowOneResult();
	TestBlockingReadReturnsTwelveBitResult();
	TestBlockingReadTimesOutWithoutConversion();
	TestAsyncReadRefusesSizeBelowOneResult();
	TestEndOfConversionInterruptFillsBufferAndCallsBack();
	TestAbortRegularDisablesEndOfConversionInterrupt();
	TestWatchdogWritesThresholdsChannelAndInterruptEnable();
	TestWatchdogOverAllChannelsClearsSingleChannelSelect();
	TestWatchdogChannelAboveSeventeenIsRefused();
	TestWatchdogNumberTwoIsRefused();
	TestSamplingEventIsRefused();
	TestInjectedGroupWritesLengthAndRanks();
	TestInjectedExternalTriggerArmsEdge();
	TestInjectedSoftwareStartSetsJswstart();
	TestStartInjectedWithoutGroupIsNoInit();
	TestReadInjectedRankOutOfRangeIsRefused();
	TestDeinitializationResetsItsRegistersAndKeepsTheSharedBits();
	TestDeinitializationDisablesARunningInstance();
	TestDeinitializedAdapterRefusesCheckedOperationsUntilSetParameters();
	TestHooksRunInOrderAndAFailingBeforeHookChangesNothing();
	TestFailingAfterHookIsReportedAfterTheReset();
	TestDestructorDeinitializesOnlyAnInitializedAdapter();
	TestSameRegularGroupOnRunningAdcStartsNothing();
	TestSameParametersOnRunningAdcStartNothing();
	TestChangedParametersOnRunningAdcStartNothingAndHoldTheNewValues();
	TestSameInjectedGroupOnRunningAdcStartsNothing();
	TestRearmingArmedInjectedTriggerOnRunningAdcStartsNothing();
	TestCalibrationOnRunningAdcStartsNothing();
	TestDeinitializationOfRunningAdcStartsNothing();
	TestAsyncExternalTriggerReadArmsExtTrigAndEventCompletes();
	TestAbortRegularClearsExtTrig();
	TestBlockingExternalTriggerReadCompletesOnEventAndDisarms();
	TestBlockingExternalTriggerReadDisarmsAfterTimeout();
	TestExternalTriggerReadOnRunningAdcStartsNothing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAdcAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestAdcAdapterF1: all checks passed\n");
	return 0;
}
