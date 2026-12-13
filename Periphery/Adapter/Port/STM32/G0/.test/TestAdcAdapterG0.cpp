#include <VHAL.h>
#include <Stm32G0AdcSim.h>
#include <Adapter/Port/STM32/G0/ADCAdapterG0.h>
#include <cstdio>


// Host tests for the G0 ADC adapter. The register model is in shim/Stm32G0AdcSim.h.


namespace {


int failureCount = 0;

ADC_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)


void ResetCase() {
	regs = ADC_TypeDef();
	simAdcDeInitCalls.clear();
	simStopCompletes = true;
	simConversionCompletes = true;
	simDisableCompletes = true;
	simRegularStops = 0;
	simRegularStarts = 0;
	simRegularStatusPolls = 0;
	simStopPollsToFinish = 0;
	simStopPollsLeft = 0;
	simDisables = 0;
}


// The adapter with a chosen resolution. The resolution is protected in the adapter, so the test sets it through this subclass.
class ResolutionAdapter : public ADCAdapterG0 {
public:
	ResolutionAdapter(ADC_TypeDef *adc, Resolution resolutionValue): ADCAdapterG0(adc) {
		parameters.resolution = resolutionValue;
	}
};



// The G0 has three analog watchdogs: 0 and 4 are refused.
void TestWatchdogRefusesNumberOutsideThree() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.high = 0xE00;

	parameters.number = 0;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	parameters.number = 4;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(adapter.DisableWatchdog(4) == ResultStatus::invalidParameter);
}



// A low threshold above the high threshold is refused.
void TestWatchdogRefusesLowAboveHigh() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.low = 0x800;
	parameters.high = 0x100;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
}



// The thresholds are 12 bits (RM0444 section 15.7), so 0x1000 cannot be held and is refused on every watchdog.
void TestWatchdogRefusesThresholdAboveTwelveBits() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.high = 0x1000;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.AWD2TR == 0U);
}



// At 8-bit resolution the comparison uses the top 8 bits, so the four low bits of each threshold must be zero (RM0444 Table 77).
// A threshold with a low bit set is refused rather than rounded; 12-bit resolution accepts it.
// At 8 bits the thresholds are 8-bit results. The register holds them left aligned in the 12-bit data (RM0444 Table 77),
// so 200 goes to HT as 0xC80 and 10 to LT as 0xA0. The same value goes to watchdog 2 (RM0444 section 15.7.2).
void TestWatchdogEightBitThresholdsAreResultUnits() {
	ResetCase();
	ResolutionAdapter eight(&regs, ADCAdapterG0::Resolution::B8);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.low = 10;
	parameters.high = 200;

	EXPECT(eight.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.AWD1TR == ((0xC80U << 16) | 0xA0U));


	ADCAdapterG0::WatchdogParameters second = parameters;
	second.number = 2;
	EXPECT(eight.SetWatchdog(second) == ResultStatus::ok);
	EXPECT(regs.AWD2TR == ((0xC80U << 16) | 0xA0U));
}



// Watchdog 1 on one channel: HT in AWD1TR bits 27:16, LT in bits 11:0, the channel in CFGR1 AWD1CH, the single-channel bit set,
// and the watchdog and its interrupt enabled.
void TestWatchdogOneSetsThresholdsAndSingleChannel() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.channel = 5;
	parameters.low = 0x100;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(((regs.AWD1TR >> 16) & 0xFFFU) == 0xE00U);
	EXPECT((regs.AWD1TR & 0xFFFU) == 0x100U);
	EXPECT(((regs.CFGR1 >> 26) & 0x1FU) == 5U);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1SGL) != 0U);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) != 0U);
	EXPECT((regs.IER & ADC_IER_AWD1IE) != 0U);
}



// Watchdog 1 on all channels: the single-channel bit is cleared.
void TestWatchdogOneAllChannelsClearsSingleChannelBit() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFFF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1SGL) == 0U);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) != 0U);
}



// Watchdog 2 takes a channel bitmask in AWD2CR: channel 3 sets bit 3 only, and the thresholds go to AWD2TR.
void TestWatchdogTwoChannelIsOneBitOfMask() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.channel = 3;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == (1U << 3));
	EXPECT(((regs.AWD2TR >> 16) & 0xFFFU) == 0xE00U);
	EXPECT((regs.IER & ADC_IER_AWD2IE) != 0U);
}



// Watchdog 3 with all channels sets the mask of the 19 channels.
void TestWatchdogThreeAllChannelsSetsFullMask() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.number = 3;
	parameters.allChannels = true;
	parameters.high = 0xFFF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.AWD3CR == 0x7FFFFU);
	EXPECT((regs.IER & ADC_IER_AWD3IE) != 0U);
}



// The channel of watchdogs 1 to 3 is 0 to 18; channel 19 is refused.
void TestWatchdogRefusesChannelAboveEighteen() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.channel = 19;
	parameters.high = 0xFFF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	parameters.number = 1;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.AWD2CR == 0U);
}



// The watchdog 2 interrupt calls onInterrupt with its number.
void TestWatchdogInterruptReportsNumber() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.allChannels = true;
	parameters.high = 0xFFF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	// The callback writes into one trail, which it captures by reference: a Callback::Function holds two pointers' worth of state.
	struct InterruptTrail {
		int calls = 0;
		uint8 seenChannel = 0xFF;
		ADCAdapterG0::Irq seenIrq = ADCAdapterG0::Irq::Conversion;
	};
	InterruptTrail trail;
	int& calls = trail.calls;
	uint8& seenChannel = trail.seenChannel;
	ADCAdapterG0::Irq& seenIrq = trail.seenIrq;
	adapter.SetOnInterrupt([&trail](ADCAdapterG0::Irq irqType, uint8 channel) {
		trail.calls++;
		trail.seenIrq = irqType;
		trail.seenChannel = channel;
	});

	regs.ISR |= ADC_ISR_AWD2;
	adapter.IrqHandler();

	EXPECT(calls == 1);
	EXPECT(seenIrq == ADCAdapterG0::Irq::Watchdog);
	EXPECT(seenChannel == 2);
	EXPECT((regs.ISR & ADC_ISR_AWD2) == 0U);
}



// DisableWatchdog turns off the chosen watchdog and its interrupt, and leaves the others as they were.
void TestDisableWatchdogTwoLeavesOthers() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFFF;
	parameters.number = 1;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	parameters.number = 2;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	EXPECT(adapter.DisableWatchdog(2) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT((regs.IER & ADC_IER_AWD2IE) == 0U);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) != 0U);
	EXPECT((regs.IER & ADC_IER_AWD1IE) != 0U);
}



// AbortWatchDog turns all three watchdogs and their interrupts off.
void TestAbortWatchDogDisablesAllThree() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFFF;
	for (uint8 number = 1; number <= 3; number++) {
		parameters.number = number;
		EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	}

	adapter.AbortWatchDog();
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) == 0U);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT(regs.AWD3CR == 0U);
	EXPECT((regs.IER & (ADC_IER_AWD1IE | ADC_IER_AWD2IE | ADC_IER_AWD3IE)) == 0U);
}


// Enabling the sampling event sets the end-of-sampling interrupt, and disabling it clears the interrupt (RM0444 section 15.4.4).
void TestSetSamplingEventEnablesAndDisablesInterrupt() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);

	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::ok);
	EXPECT((regs.IER & ADC_IER_EOSMPIE) != 0U);

	EXPECT(adapter.SetSamplingEvent(false) == ResultStatus::ok);
	EXPECT((regs.IER & ADC_IER_EOSMPIE) == 0U);
}



// The end-of-sampling interrupt calls onInterrupt with Irq::Sampling and channel 0, and clears the flag.
void TestSamplingInterruptReportsSampling() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::ok);
	// The callback writes into one trail, which it captures by reference: a Callback::Function holds two pointers' worth of state.
	struct InterruptTrail {
		int calls = 0;
		ADCAdapterG0::Irq seenIrq = ADCAdapterG0::Irq::Conversion;
		uint8 seenChannel = 0xFF;
	};
	InterruptTrail trail;
	int& calls = trail.calls;
	ADCAdapterG0::Irq& seenIrq = trail.seenIrq;
	uint8& seenChannel = trail.seenChannel;
	adapter.SetOnInterrupt([&trail](ADCAdapterG0::Irq irqType, uint8 channel) {
		trail.calls++;
		trail.seenIrq = irqType;
		trail.seenChannel = channel;
	});

	regs.ISR |= ADC_ISR_EOSMP;
	adapter.IrqHandler();

	EXPECT(calls == 1);
	EXPECT(seenIrq == ADCAdapterG0::Irq::Sampling);
	EXPECT(seenChannel == 0);
	EXPECT((regs.ISR & ADC_ISR_EOSMP) == 0U);
}



// AbortSampling turns the end-of-sampling interrupt off, so a later flag does not call the callback.
void TestAbortSamplingDisablesInterrupt() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::ok);

	adapter.AbortSampling();
	EXPECT((regs.IER & ADC_IER_EOSMPIE) == 0U);
}



// At 8 bits a high above 255 is refused, and nothing is written.
void TestWatchdogRefusesThresholdAboveResolution() {
	ResetCase();
	ResolutionAdapter eight(&regs, ADCAdapterG0::Resolution::B8);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.high = 256;

	EXPECT(eight.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.AWD1TR == 0U);
}



// The default parameters are accepted on each of the three watchdogs. Their high is FullScale, the top of the range.
void TestWatchdogDefaultParametersAreAccepted() {
	for (uint8 number = 1; number <= 3; number++) {
		ResetCase();
		ADCAdapterG0 adapter(&regs);
		ADCAdapterG0::WatchdogParameters parameters;
		parameters.number = number;

		EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	}
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(((regs.AWD1TR >> 16) & 0xFFFU) == 0xFFFU);
}



// AbortWatchDog stops the watchdogs and leaves the overrun interrupt alone.
void TestAbortWatchDogLeavesOverrunInterrupt() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	LL_ADC_EnableIT_OVR(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	adapter.AbortWatchDog();
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) == 0U);
	EXPECT((regs.IER & ADC_IER_OVRIE) != 0U);
}


// A regular group with an external trigger takes the rising edge in CFGR1 EXTEN, and the async read sets ADSTART, so the
// hardware trigger is honoured (RM0444 section 15.3.12).
void TestRegularExternalTriggerArmsAndAsyncReadStarts() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };

	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);

	EXPECT((regs.CFGR1 & ADC_CFGR1_EXTEN_Msk) == LL_ADC_REG_TRIG_EXT_RISING);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
}



// A software-triggered group clears EXTEN and its async read starts at once.
void TestRegularSoftwareAsyncReadStartsNow() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };

	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);

	EXPECT((regs.CFGR1 & ADC_CFGR1_EXTEN_Msk) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
}


// CFGR1 is written only while the ADC is disabled (RM0444 section 15.12.4). Watchdog 1 on an enabled ADC with a running group stops
// the group (ADSTP, section 15.3.14), disables the ADC (ADDIS, section 15.3.4), writes the bits and enables the ADC again. The group
// is started again (ADSTART) after the write, so the running acquisition is kept.
void TestWatchdogOneOnRunningGroupStopsAndEnablesAgain() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	regs.CR = ADC_CR_ADEN | ADC_CR_ADSTART;
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.channel = 3;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) != 0U);
	EXPECT(((regs.CFGR1 >> 26) & 0x1FU) == 3U);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1SGL) != 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
}



// When the bits already have the wanted value, nothing is written, so a running group is not stopped.
void TestWatchdogOneWithMatchingBitsLeavesRunningGroup() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.channel = 3;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	regs.CR = ADC_CR_ADEN | ADC_CR_ADSTART;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
}



// A stop that does not complete ends the wait with timeout, and the bits are not written.
void TestWatchdogOneReturnsTimeoutWhenGroupDoesNotStop() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	regs.CR = ADC_CR_ADEN | ADC_CR_ADSTART;
	simStopCompletes = false;
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::timeout);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) == 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
}



// A disable that does not complete ends the wait with timeout, and the bits are not written.
void TestWatchdogOneReturnsTimeoutWhenAdcDoesNotDisable() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	regs.CR = ADC_CR_ADEN;
	simDisableCompletes = false;
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::timeout);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) == 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
}



// Disabling watchdog 1 on a running group clears its enable and its interrupt, and the group is started again.
void TestDisableWatchdogOneOnRunningGroupClearsEnable() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::WatchdogParameters parameters;
	parameters.high = 0xE00;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	regs.CR = ADC_CR_ADEN | ADC_CR_ADSTART;
	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::ok);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) == 0U);
	EXPECT((regs.IER & ADC_IER_AWD1IE) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
}



// A probe reads the state that the port keeps, which the public API does not show.
class AdcProbeG0 : public ADCAdapterG0 {
public:
	AdcProbeG0(ADC_TypeDef *adc): ADCAdapterG0(adc) { }

	PeripheryState State() const {
		return peripheryState;
	}

	ResultStatus OperationState() const {
		return state;
	}
};


// A continuous interrupt read that runs while watchdog 1 is set (or disabled). The write stops the group, disables and enables the
// ADC (RM0444 sections 15.12.4, 15.3.14, 15.3.4), then starts the group again. The read keeps its state and its buffer position:
// the conversions after the write fill the buffer from where they stopped. The conversions during the gap are lost on hardware.
void FeedContinuousSample(ADCAdapterG0 &adapter, ADC_TypeDef &adc, uint32 sample) {
	adc.DR = sample;
	adc.ISR |= ADC_ISR_EOC;
	adapter.IrqHandler();
}


void TestWatchdogOneKeepsContinuousInterruptReadRunning() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		if (irqType == ADCAdapterG0::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSample(adapter, regs, 0x111);
	FeedContinuousSample(adapter, regs, 0x222);
	FeedContinuousSample(adapter, regs, 0x333);
	EXPECT(conversions == 0);

	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
	EXPECT((regs.IER & ADC_IER_EOCIE) != 0U);

	FeedContinuousSample(adapter, regs, 0x444);
	EXPECT(conversions == 1);
	EXPECT(buffer[0] == 0x111);
	EXPECT(buffer[1] == 0x222);
	EXPECT(buffer[2] == 0x333);
	EXPECT(buffer[3] == 0x444);
}



// The same for DisableWatchdog(1): the group is started again, the state stays busy, and the buffer keeps filling.
void TestDisableWatchdogOneKeepsContinuousInterruptReadRunning() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		if (irqType == ADCAdapterG0::Irq::Conversion) {
			conversions++;
		}
	});

	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSample(adapter, regs, 0x111);
	FeedContinuousSample(adapter, regs, 0x222);
	FeedContinuousSample(adapter, regs, 0x333);

	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::ok);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) == 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);

	FeedContinuousSample(adapter, regs, 0x444);
	EXPECT(conversions == 1);
	EXPECT(buffer[0] == 0x111);
	EXPECT(buffer[1] == 0x222);
	EXPECT(buffer[2] == 0x333);
	EXPECT(buffer[3] == 0x444);
}



// Watchdog 1 on a continuous interrupt read: CFGR1 is written with the ADC disabled, and the interrupt enable of watchdog 1 is written
// only while ADSTART = 0 (RM0444 section 15.12.2). The enable is written after the group is started again, so it is kept.
void TestWatchdogOneOnContinuousReadEnablesInterrupt() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSample(adapter, regs, 0x111);

	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT((regs.IER & ADC_IER_AWD1IE) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// Watchdog 2 on a continuous interrupt read: AWD2CR is written only while ADEN = 0 (RM0444 section 15.12.13), so the group is stopped,
// the ADC is disabled, the mask is written, the ADC is enabled, and the group is started again. The read keeps its state.
void TestWatchdogTwoOnContinuousReadStopsAndStartsAgain() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		if (irqType == ADCAdapterG0::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSample(adapter, regs, 0x111);
	FeedContinuousSample(adapter, regs, 0x222);
	FeedContinuousSample(adapter, regs, 0x333);

	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.number = 2;
	watchdog.channel = 3;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == (1U << 3));
	EXPECT((regs.IER & ADC_IER_AWD2IE) != 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);

	FeedContinuousSample(adapter, regs, 0x444);
	EXPECT(conversions == 1);
	EXPECT(buffer[0] == 0x111);
	EXPECT(buffer[1] == 0x222);
	EXPECT(buffer[2] == 0x333);
	EXPECT(buffer[3] == 0x444);
}



// Watchdog 2 disabled on a continuous interrupt read: the channel mask and the interrupt enable are cleared with the group restarted.
void TestDisableWatchdogTwoOnContinuousReadKeepsReadRunning() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.number = 2;
	watchdog.channel = 3;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		if (irqType == ADCAdapterG0::Irq::Conversion) {
			conversions++;
		}
	});
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSample(adapter, regs, 0x111);
	FeedContinuousSample(adapter, regs, 0x222);
	FeedContinuousSample(adapter, regs, 0x333);

	EXPECT(adapter.DisableWatchdog(2) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT((regs.IER & ADC_IER_AWD2IE) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);

	FeedContinuousSample(adapter, regs, 0x444);
	EXPECT(conversions == 1);
	EXPECT(buffer[3] == 0x444);
}



// A stop that does not complete ends a watchdog 2 write with timeout: the mask is not written, the ADC stays enabled, and the read is
// abandoned (state ready) because its group was stopped by the write.
void TestWatchdogTwoReturnsTimeoutAndAbandonsReadWhenStopHangs() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	simStopCompletes = false;
	adapter.SetTimeout(20);
	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.number = 2;
	watchdog.channel = 3;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::timeout);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);
}



// Watchdog 1 on a continuous read of two ranks: CFGR1 needs ADEN = 0, so the ADC would be disabled and the regular group stopped. A stop
// resets the scan sequence (RM0444 section 15.3.14), so the write is refused with busy, and nothing is written, the threshold included.
void TestWatchdogOneBusyOnTwoRankReadWritesNothing() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 }, { 2, 1000 } }) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	uint32 cfgr1Before = regs.CFGR1;
	uint32 ierBefore = regs.IER;
	uint32 awd1TrBefore = regs.AWD1TR;
	uint32 disablesBefore = simDisables;
	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::busy);
	EXPECT(regs.CFGR1 == cfgr1Before);
	EXPECT(regs.IER == ierBefore);
	EXPECT(regs.AWD1TR == awd1TrBefore);
	EXPECT(simDisables == disablesBefore);
	EXPECT(simRegularStops == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// Watchdogs 2 and 3 on a continuous read of two ranks: AWD2CR and AWD3CR need ADEN = 0 (sections 15.12.13 and 15.12.14), so the write is
// refused with busy, and its threshold is not written either.
void TestWatchdogTwoAndThreeBusyOnTwoRankReadWriteNothing() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 }, { 2, 1000 } }) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.number = 2;
	watchdog.channel = 3;
	watchdog.high = 0xE0;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::busy);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT(regs.AWD2TR == 0U);

	watchdog.number = 3;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::busy);
	EXPECT(regs.AWD3CR == 0U);
	EXPECT(regs.AWD3TR == 0U);
	EXPECT(simRegularStops == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
}



// The interrupt enable of a watchdog on a continuous read of two ranks: IER needs ADSTART = 0 (section 15.12.2), and a stop resets the scan
// sequence. Clearing AWD2IE with AWD2CR already clear is refused with busy, and the enable stays set.
void TestDisableWatchdogTwoInterruptOnlyBusyOnTwoRankReadWritesNothing() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	regs.IER |= ADC_IER_AWD2IE;
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 }, { 2, 1000 } }) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(adapter.DisableWatchdog(2) == ResultStatus::busy);
	EXPECT((regs.IER & ADC_IER_AWD2IE) != 0U);
	EXPECT(simRegularStops == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
}



// The thresholds have no write condition (RM0444 section 15.7.4): on a continuous read of two ranks, a new threshold of an enabled watchdog
// is written with no stop, and the read keeps running.
void TestWatchdogOneThresholdsOnTwoRankReadStopNothing() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 }, { 2, 1000 } }) == ResultStatus::ok);

	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	watchdog.high = 0xD00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT(((regs.AWD1TR >> 16) & 0xFFFU) == 0xD00U);
	EXPECT(simRegularStops == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// One window per call on a continuous read of one rank: watchdog 1 stops the group once, disables the ADC once (section 15.3.4), enables it,
// and starts the group once. The read keeps running.
void TestWatchdogOneOpensOneWindowOnContinuousReadOfOneRank() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	uint32 disablesBefore = simDisables;
	uint32 stopsBefore = simRegularStops;
	uint32 startsBefore = simRegularStarts;
	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT(simDisables - disablesBefore == 1U);
	EXPECT(simRegularStops - stopsBefore == 1U);
	EXPECT(simRegularStarts - startsBefore == 1U);
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// A running ADC: the default parameters, which SetParameters() applies.
void StartAdc(ADCAdapterG0 &adapter) {
	ADCAdapterG0::Parameters parameters;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
}


// Deinitialization() ends the transfers, then LL_ADC_DeInit resets this instance alone, once.
void TestDeinitializationResetsItsAdcOnce() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	StartAdc(adapter);
	simAdcDeInitCalls.clear();

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(simAdcDeInitCalls.size() == 1 && simAdcDeInitCalls[0] == &regs);
	EXPECT(regs.CR == 0);
	EXPECT(adapter.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call: the ADC keeps its registers, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	StartAdc(adapter);
	ADC_TypeDef before = regs;
	simAdcDeInitCalls.clear();
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT(simAdcDeInitCalls.empty());
	EXPECT(regs.CR == before.CR);
	EXPECT(regs.CFGR1 == before.CFGR1);
	EXPECT(adapter.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs before the reset, and the after-hook runs once the instance is reset.
void TestHooksRunAroundTheReset() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	StartAdc(adapter);
	simAdcDeInitCalls.clear();
	size_t resetsSeenByBeforeHook = 99;
	size_t resetsSeenByAfterHook = 99;
	adapter.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByBeforeHook = simAdcDeInitCalls.size();
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByAfterHook = simAdcDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(resetsSeenByBeforeHook == 0);
	EXPECT(resetsSeenByAfterHook == 1);
}


// After the call, the operations that return a status return noInit and write no register. SetParameters() makes them work again.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	StartAdc(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	ADC_TypeDef after = regs;

	uint16 buffer[1] = { 0 };
	ADCAdapterG0::RegularParameters regularParameters;
	const std::initializer_list<ADCAdapterG0::RegularChannel> regularGroup = { { 1, 1000 } };
	ADCAdapterG0::WatchdogParameters watchdog;
	EXPECT(adapter.ReadArray(buffer, 1) == ResultStatus::noInit);
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::noInit);
	EXPECT(adapter.ConfigRegularGroup(regularParameters, regularGroup) == ResultStatus::noInit);
	EXPECT(adapter.StartInjected() == ResultStatus::noInit);
	EXPECT(adapter.Calibration() == ResultStatus::noInit);
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::noInit);
	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::noInit);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::noInit);
	EXPECT(regs.CR == after.CR);
	EXPECT(regs.CFGR1 == after.CFGR1);
	EXPECT(regs.IER == after.IER);
	EXPECT(regs.AWD1TR == after.AWD1TR);

	StartAdc(adapter);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::ok);
	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::ok);
}


// The destructor turns off only an ADC that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedAdc() {
	ResetCase();
	{
		ADCAdapterG0 neverInitialized(&regs);
	}
	EXPECT(simAdcDeInitCalls.empty());

	{
		ADCAdapterG0 initialized(&regs);
		StartAdc(initialized);
		simAdcDeInitCalls.clear();
	}
	EXPECT(simAdcDeInitCalls.size() == 1);

	{
		ADCAdapterG0 deinitialized(&regs);
		StartAdc(deinitialized);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simAdcDeInitCalls.clear();
	}
	EXPECT(simAdcDeInitCalls.empty());
}


// A continuous interrupt read on a hardware trigger keeps ADSTART set (RM0444 section 15.3.12). AbortRegular stops it, so ADSTART and
// ADSTP are clear and the next trigger edge converts nothing.
void TestAbortRegularStopsHardwareContinuousReadSoNextTriggerConvertsNothing() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		if (irqType == ADCAdapterG0::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(SimHardwareTriggerEvent(&regs));
	FeedContinuousSample(adapter, regs, 0x111);
	EXPECT(conversions == 0);

	adapter.AbortRegular();
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);

	bool converted = SimHardwareTriggerEvent(&regs);
	EXPECT(!converted);
	EXPECT(conversions == 0);
}



// A synchronous read on a hardware trigger stops its group after the last conversion, in thread context, with the bounded wait. When it
// returns, ADSTART and ADSTP are clear (RM0444 sections 15.3.12 and 15.3.14).
void TestHardwareTriggeredSynchronousReadLeavesGroupStopped() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	regs.DR = 0x321;
	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArray(buffer, 1) == ResultStatus::ok);
	EXPECT(buffer[0] == 0x321);
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
	EXPECT(simRegularStops == 1U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);
}



// A synchronous read on a hardware trigger whose trigger never comes runs out the timeout. The group is armed (ADSTART is set), so the read
// stops it before it returns timeout (RM0444 sections 15.3.12 and 15.3.14). A trigger that comes later converts nothing.
void TestSynchronousReadTimeoutOnHardwareTriggerStopsGroup() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	adapter.SetTimeout(20);

	simConversionCompletes = false;
	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArray(buffer, 1) == ResultStatus::timeout);
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
	EXPECT(simRegularStops == 1U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);

	EXPECT(!SimHardwareTriggerEvent(&regs));
	EXPECT((regs.ISR & ADC_ISR_EOC) == 0U);
}



// A single interrupt read on a hardware trigger: the last conversion sets ADSTP and does not wait. The interrupt only reads the status, so
// the stop is still pending after it (ADSTP = 1) and it made at most two status reads. The stop completes two polls later. The next read
// start waits for it, then starts, without stopping the group again.
void TestSingleInterruptReadOnHardwareTriggerSetsStopWithoutWaiting() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		if (irqType == ADCAdapterG0::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);
	simStopPollsToFinish = 2;
	EXPECT(SimHardwareTriggerEvent(&regs));

	uint32 pollsBeforeInterrupt = simRegularStatusPolls;
	FeedContinuousSample(adapter, regs, 0x456);
	EXPECT(conversions == 1);
	EXPECT(buffer[0] == 0x456);
	EXPECT(simRegularStatusPolls - pollsBeforeInterrupt <= 2U);
	EXPECT((regs.CR & ADC_CR_ADSTP) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(simRegularStops == 1U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);

	uint32 startsBeforeRead = simRegularStarts;
	uint32 pollsBeforeRead = simRegularStatusPolls;
	uint16 nextBuffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(nextBuffer, 1) == ResultStatus::ok);
	EXPECT(simRegularStatusPolls > pollsBeforeRead);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(simRegularStops == 1U);
	EXPECT(simRegularStarts - startsBeforeRead == 1U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// A software-triggered single interrupt read: the group ends at its one conversion with ADSTART cleared, so the last conversion issues no
// ADSTP.
void TestSoftwareSingleInterruptReadIssuesNoStop() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		if (irqType == ADCAdapterG0::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);
	FeedContinuousSample(adapter, regs, 0x789);
	EXPECT(conversions == 1);
	EXPECT(buffer[0] == 0x789);
	EXPECT(simRegularStops == 0U);
	EXPECT((regs.CR & (ADC_CR_ADSTART | ADC_CR_ADSTP)) == 0U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);
}



// AbortRegular returns nothing: a stop that never finishes is ignored, and the abort still disables the end and overrun interrupts
// and leaves the read ready.
void TestAbortRegularIgnoresStopThatNeverFinishes() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simStopCompletes = false;
	adapter.AbortRegular();
	EXPECT((regs.IER & ADC_IER_EOCIE) == 0U);
	EXPECT((regs.IER & ADC_IER_OVRIE) == 0U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);
}



// AbortWatchDog leaves the state of the regular read alone. A one-rank continuous read stays busy while its group runs on.
void TestAbortWatchDogKeepsOneRankContinuousReadBusy() {
	ResetCase();
	AdcProbeG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	ADCAdapterG0::WatchdogParameters watchdog;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);

	adapter.AbortWatchDog();
	EXPECT((regs.CFGR1 & ADC_CFGR1_AWD1EN) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}


} // namespace


// A regular group reconfigured after a finished read takes effect. The read enables the ADC and leaves it enabled. CFGR1 is programmed
// only while ADEN = 0 (RM0444 section 15.12.4), so the configuration disables the ADC for the write and enables it again, and the
// calibration is kept (section 15.3.3).
void TestReconfigureAfterFinishedReadTakesEffect() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Single;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 sample = 0;
	EXPECT(adapter.ReadArray(&sample, 1) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);

	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	EXPECT((regs.CFGR1 & ADC_CFGR1_CONT) != 0U);
}



// A regular configuration during a continuous read is refused with busy, and nothing is written and nothing is stopped. ADSTART = 1 is a
// read in progress: CHSELR and SMPR need ADSTART = 0 (RM0444 sections 15.12.10 and 15.12.6), and the read is not stopped under the caller.
// After AbortRegular the same configuration is accepted.
void TestConfigRegularGroupRefusedWhileContinuousReadRuns() {
	ResetCase();
	ADCAdapterG0 adapter(&regs);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG0::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);

	ADC_TypeDef before = regs;
	uint32 stopsBefore = simRegularStops;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 2, 5000 } }) == ResultStatus::busy);
	EXPECT(regs.CHSELR == before.CHSELR);
	EXPECT(regs.SMPR == before.SMPR);
	EXPECT(regs.CFGR1 == before.CFGR1);
	EXPECT(regs.CR == before.CR);
	EXPECT(simRegularStops == stopsBefore);

	adapter.AbortRegular();
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 2, 5000 } }) == ResultStatus::ok);
	EXPECT((regs.CFGR1 & ADC_CFGR1_CONT) != 0U);
}



int main() {
	TestConfigRegularGroupRefusedWhileContinuousReadRuns();
	TestReconfigureAfterFinishedReadTakesEffect();
	TestAbortRegularStopsHardwareContinuousReadSoNextTriggerConvertsNothing();
	TestHardwareTriggeredSynchronousReadLeavesGroupStopped();
	TestSynchronousReadTimeoutOnHardwareTriggerStopsGroup();
	TestSingleInterruptReadOnHardwareTriggerSetsStopWithoutWaiting();
	TestSoftwareSingleInterruptReadIssuesNoStop();
	TestAbortRegularIgnoresStopThatNeverFinishes();
	TestAbortWatchDogKeepsOneRankContinuousReadBusy();
	TestWatchdogRefusesNumberOutsideThree();
	TestWatchdogRefusesLowAboveHigh();
	TestWatchdogRefusesThresholdAboveTwelveBits();
	TestWatchdogEightBitThresholdsAreResultUnits();
	TestWatchdogOneSetsThresholdsAndSingleChannel();
	TestWatchdogOneAllChannelsClearsSingleChannelBit();
	TestWatchdogTwoChannelIsOneBitOfMask();
	TestWatchdogThreeAllChannelsSetsFullMask();
	TestWatchdogRefusesChannelAboveEighteen();
	TestWatchdogInterruptReportsNumber();
	TestDisableWatchdogTwoLeavesOthers();
	TestAbortWatchDogDisablesAllThree();
	TestSetSamplingEventEnablesAndDisablesInterrupt();
	TestSamplingInterruptReportsSampling();
	TestAbortSamplingDisablesInterrupt();
	TestWatchdogEightBitThresholdsAreResultUnits();
	TestWatchdogRefusesThresholdAboveResolution();
	TestWatchdogDefaultParametersAreAccepted();
	TestAbortWatchDogLeavesOverrunInterrupt();
	TestRegularExternalTriggerArmsAndAsyncReadStarts();
	TestRegularSoftwareAsyncReadStartsNow();
	TestWatchdogOneOnRunningGroupStopsAndEnablesAgain();
	TestWatchdogOneWithMatchingBitsLeavesRunningGroup();
	TestWatchdogOneReturnsTimeoutWhenGroupDoesNotStop();
	TestWatchdogOneReturnsTimeoutWhenAdcDoesNotDisable();
	TestDisableWatchdogOneOnRunningGroupClearsEnable();
	TestWatchdogOneKeepsContinuousInterruptReadRunning();
	TestDisableWatchdogOneKeepsContinuousInterruptReadRunning();
	TestWatchdogOneOnContinuousReadEnablesInterrupt();
	TestWatchdogTwoOnContinuousReadStopsAndStartsAgain();
	TestDisableWatchdogTwoOnContinuousReadKeepsReadRunning();
	TestWatchdogTwoReturnsTimeoutAndAbandonsReadWhenStopHangs();
	TestWatchdogOneBusyOnTwoRankReadWritesNothing();
	TestWatchdogTwoAndThreeBusyOnTwoRankReadWriteNothing();
	TestDisableWatchdogTwoInterruptOnlyBusyOnTwoRankReadWritesNothing();
	TestWatchdogOneThresholdsOnTwoRankReadStopNothing();
	TestWatchdogOneOpensOneWindowOnContinuousReadOfOneRank();
	TestDeinitializationResetsItsAdcOnce();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunAroundTheReset();
	TestOperationsReturnNoInitUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedAdc();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 ADC checks passed\n");
	return 0;
}
