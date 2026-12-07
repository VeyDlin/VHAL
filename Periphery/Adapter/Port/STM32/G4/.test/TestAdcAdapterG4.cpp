#include <VHAL.h>
#include <Stm32G4AdcSim.h>
#include <Adapter/Port/STM32/G4/ADCAdapterG4.h>
#include <cstdio>
#include <span>


// Host tests for the G4 ADC adapter. The register model is in shim/Stm32G4AdcSim.h.


namespace {


int failureCount = 0;

ADC_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)


void ResetCase() {
	regs = ADC_TypeDef();
	simConversionCompletes = true;
	simStopCompletes = true;
	simInjectedStopCompletes = true;
	simRegularStops = 0;
	simRegularStarts = 0;
	simRegularStatusPolls = 0;
	simStopPollsToFinish = 0;
	simStopPollsLeft = 0;
	simInjectedStops = 0;
	simInjectedStarts = 0;
	simDifselWrites = 0;
}



// The injected group of one or two channels: JL holds the length minus one, and rank r takes JSQr, so the channels fill
// the first slots (RM0440 section 21.7.16).
void TestInjectedGroupOfTwoFillsRanksInOrder() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 3, 1000 }, { 7, 1000 } }) == ResultStatus::ok);
	EXPECT((regs.JSQR & ADC_JSQR_JL_Msk) == 1U);
	EXPECT(((regs.JSQR >> 9) & 0x1FU) == 3U);
	EXPECT(((regs.JSQR >> 15) & 0x1FU) == 7U);
}



// A group of one channel is JL = 0 with the channel in JSQ1.
void TestInjectedGroupOfOneFillsFirstSlot() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 5, 1000 } }) == ResultStatus::ok);
	EXPECT((regs.JSQR & ADC_JSQR_JL_Msk) == 0U);
	EXPECT(((regs.JSQR >> 9) & 0x1FU) == 5U);
}



// The injected group has four ranks at most, so a fifth channel is refused.
void TestInjectedGroupRefusesFifthChannel() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 0, 1000 }, { 1, 1000 }, { 2, 1000 }, { 3, 1000 }, { 4, 1000 } }) == ResultStatus::invalidParameter);
}



// With the default parameters the trigger is software: StartInjected sets JADSTART and enables the end-of-sequence interrupt.
void TestInjectedStartWithSoftwareTriggerStartsConversion() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);

	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);
	EXPECT((regs.IER & ADC_IER_JEOSIE) != 0U);
}



// An external trigger is armed: its source goes to JSQR JEXTSEL, the edge to JEXTEN, and JADSTART is set. RM0440 section 21.4.15
// says an injected hardware trigger takes effect once JADSTART = 1, and is ignored while JADSTART = 0.
void TestInjectedStartWithExternalTriggerArmsIt() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::InjectedParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };

	EXPECT(adapter.ConfigInjectedGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);

	EXPECT(((regs.JSQR >> 2) & 0x1FU) == 3U);
	EXPECT((regs.JSQR & ADC_JSQR_JEXTEN_Msk) == LL_ADC_INJ_TRIG_EXT_RISING);
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);
}



// ReadInjected returns the JDR of the rank. Ranks 1 to 4 are valid; any other rank is refused.
void TestReadInjectedReturnsRankData() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	regs.JDR[1] = 0x0123;

	Result<uint16> value = adapter.ReadInjected(2);
	EXPECT(value.IsOk());
	EXPECT(value.Value() == 0x0123);
	EXPECT(adapter.ReadInjected(0).IsErr());
	EXPECT(adapter.ReadInjected(5).IsErr());
}



// ReadInjectedGroup starts the group and copies the result of each rank. A buffer shorter than the group is refused.
void TestReadInjectedGroupCopiesRanks() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 }, { 2, 1000 } }) == ResultStatus::ok);
	regs.JDR[0] = 0x0111;
	regs.JDR[1] = 0x0222;
	uint16 shortBuffer[1] = { 0 };
	uint16 buffer[2] = { 0, 0 };

	EXPECT(adapter.ReadInjectedGroup(std::span<uint16>(shortBuffer, 1)) == ResultStatus::invalidParameter);
	EXPECT(adapter.ReadInjectedGroup(std::span<uint16>(buffer, 2)) == ResultStatus::ok);
	EXPECT(buffer[0] == 0x0111);
	EXPECT(buffer[1] == 0x0222);
}



// The group never ends, so the wait for its end runs out the timeout.
void TestReadInjectedGroupTimesOutWhenGroupNeverEnds() {
	ResetCase();
	simConversionCompletes = false;
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	adapter.SetTimeout(20);
	uint16 buffer[1] = { 0 };

	EXPECT(adapter.ReadInjectedGroup(std::span<uint16>(buffer, 1)) == ResultStatus::timeout);
}



// The adapter that exposes the regular data it stores, so a test can see whether an interrupt touched it.
class ProbeAdapterG4 : public ADCAdapterG4 {
public:
	ProbeAdapterG4(ADC_TypeDef *adc): ADCAdapterG4(adc) { }

	uint16 LastData() const {
		return lastData;
	}
};



// The end of an injected group calls onInterrupt with the injected source, and the callback reads the rank through
// ReadInjected. The regular data register is not read: the injected interrupt used to store DR into lastData.
void TestInjectedInterruptReportsEndAndLeavesRegularDataAlone() {
	ResetCase();
	ProbeAdapterG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	regs.DR = 0xDEAD;
	regs.JDR[0] = 0x0123;
	// The callback writes into one trail, and captures it with the adapter by reference: a Callback::Function holds two pointers' worth of state.
	struct InterruptTrail {
		int calls = 0;
		uint16 seen = 0;
		uint8 seenChannel = 0xFF;
		ADCAdapterG4::Irq seenIrq = ADCAdapterG4::Irq::Conversion;
	};
	InterruptTrail trail;
	int& calls = trail.calls;
	uint16& seen = trail.seen;
	uint8& seenChannel = trail.seenChannel;
	ADCAdapterG4::Irq& seenIrq = trail.seenIrq;
	adapter.SetOnInterrupt([&trail, &adapter](ADCAdapterG4::Irq irqType, uint8 channel) {
		trail.calls++;
		trail.seenIrq = irqType;
		trail.seenChannel = channel;
		trail.seen = adapter.ReadInjected(1).Value();
	});

	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	regs.ISR |= ADC_ISR_JEOS;
	adapter.IrqHandler();

	EXPECT(calls == 1);
	EXPECT(seenIrq == ADCAdapterG4::Irq::Injected);
	EXPECT(seenChannel == 0);
	EXPECT(seen == 0x0123);
	EXPECT(adapter.LastData() == 0);
	EXPECT((regs.IER & ADC_IER_JEOSIE) == 0U);
}



// AbortInjected stops the end-of-sequence interrupt that StartInjected enabled.
void TestAbortInjectedDisablesEndInterrupt() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);

	adapter.AbortInjected();
	EXPECT((regs.IER & ADC_IER_JEOSIE) == 0U);
}


// A G4 adapter at a chosen resolution. The resolution is protected in the adapter, so the test sets it here.
class ResolutionAdapterG4 : public ADCAdapterG4 {
public:
	ResolutionAdapterG4(ADC_TypeDef *adc, Resolution resolutionValue): ADCAdapterG4(adc) {
		parameters.resolution = resolutionValue;
	}
};



// Watchdogs 1 to 3 exist on the G4 (RM0440 section 21.4.28). Number 0 and 4 are refused by both set and disable.
void TestWatchdogRefusesNumberOutsideThree() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.high = 0xEF;

	parameters.number = 0;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	parameters.number = 4;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(adapter.DisableWatchdog(4) == ResultStatus::invalidParameter);
}



// A low threshold above the high threshold is refused.
void TestWatchdogRefusesLowAboveHigh() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.low = 0x800;
	parameters.high = 0x100;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
}



// Watchdog 1 compares 12-bit data, so 0x1000 is refused and 0xFFF is accepted.
void TestWatchdogOneRefusesThresholdAboveTwelveBits() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 1;
	parameters.high = 0x1000;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.TR1 == 0U);
	parameters.high = 0xFFF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
}



// Watchdogs 2 and 3 compare 8-bit data (RM0440 Table 174), so a threshold above 0xFF is refused, and the default high of
// 0xFFFF is one of them. The 8-bit high goes to bits 23:16 of TR2 and the low to bits 7:0.
// Watchdog 2 compares DATA[11:4] at 12 bits, so the thresholds must be multiples of 16 (low) or one less than a multiple of 16
// (high). A low of 0x0F and a high of 0xF0 cannot be held, and are refused without writing.
void TestWatchdogTwoRefusesInexactEdgesAtTwelveBits() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.low = 0x0F;
	parameters.high = 0xEF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);

	parameters.low = 0;
	parameters.high = 0xF0;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);

	parameters.high = 0x1000;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.TR2 == 0U);
}



// The exact edges are accepted: a low of 0x10 and a high of 0xEF give LT8 1 and HT8 14, and FullScale gives HT8 0xFF.
void TestWatchdogTwoAcceptsExactEdgesAtTwelveBits() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.low = 0x10;
	parameters.high = 0xEF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.TR2 == ((0x0EU << 16) | 0x01U));

	parameters.low = 0;
	parameters.high = ADCAdapterG4::WatchdogParameters::FullScale;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.TR2 == (0xFFU << 16));
}



// At 8-bit resolution the comparison uses the top 8 bits, so the low 4 bits of each threshold of watchdog 1 must be zero
// (RM0440 Table 173). A threshold with a low bit set is refused rather than rounded.
// At 8 bits the thresholds of watchdog 1 are 8-bit results, shifted into the left-aligned 12-bit data (RM0440 Table 173).
// 200 goes to HT as 0xC80 and 10 to LT as 0xA0, so no threshold is rounded.
void TestWatchdogOneEightBitThresholdsAreResultUnits() {
	ResetCase();
	ResolutionAdapterG4 eight(&regs, ADCAdapterG4::Resolution::B8);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.low = 10;
	parameters.high = 200;

	EXPECT(eight.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.TR1 == ((0xC80U << 16) | 0xA0U));

	parameters.high = 256;
	EXPECT(eight.SetWatchdog(parameters) == ResultStatus::invalidParameter);
}



// Watchdog 1 on one channel: the channel is in CFGR AWD1CH (bits 30:26), the single-channel bit is set, the watchdog is
// enabled, and its interrupt is enabled.
void TestWatchdogOneSetsChannelAndEnables() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.channel = 5;
	parameters.low = 0x100;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(((regs.TR1 >> 16) & 0xFFFU) == 0xE00U);
	EXPECT((regs.TR1 & 0xFFFU) == 0x100U);
	EXPECT(((regs.CFGR >> 26) & 0x1FU) == 5U);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1SGL) != 0U);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) != 0U);
	EXPECT((regs.IER & ADC_IER_AWD1IE) != 0U);
}



// Watchdog 1 on all channels clears the single-channel bit.
void TestWatchdogOneAllChannelsClearsSingleChannelBit() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFFF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1SGL) == 0U);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) != 0U);
}



// Watchdog 2 takes a channel bitmask in AWD2CR: channel 3 sets bit 3 only.
void TestWatchdogTwoChannelIsOneBitOfMask() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.channel = 3;
	parameters.high = 0xEF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == (1U << 3));
	EXPECT((regs.IER & ADC_IER_AWD2IE) != 0U);
}



// Watchdog 3 with all channels sets the mask of the 19 channels, bits 18:0.
void TestWatchdogThreeAllChannelsSetsFullMask() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 3;
	parameters.allChannels = true;
	parameters.high = 0xFF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.AWD3CR == 0x7FFFFU);
	EXPECT((regs.IER & ADC_IER_AWD3IE) != 0U);
}



// The channel of a watchdog is 0 to 18; channel 19 is refused and writes nothing.
void TestWatchdogRefusesChannelAboveEighteen() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.channel = 19;
	parameters.high = 0xEF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	parameters.number = 1;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.AWD2CR == 0U);
}



// The watchdog 3 interrupt calls onInterrupt with Irq::Watchdog and the number 3.
void TestWatchdogInterruptReportsNumber() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 3;
	parameters.allChannels = true;
	parameters.high = 0xFF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	// The callback writes into one trail, which it captures by reference: a Callback::Function holds two pointers' worth of state.
	struct InterruptTrail {
		int calls = 0;
		uint8 seenChannel = 0xFF;
		ADCAdapterG4::Irq seenIrq = ADCAdapterG4::Irq::Conversion;
	};
	InterruptTrail trail;
	int& calls = trail.calls;
	uint8& seenChannel = trail.seenChannel;
	ADCAdapterG4::Irq& seenIrq = trail.seenIrq;
	adapter.SetOnInterrupt([&trail](ADCAdapterG4::Irq irqType, uint8 channel) {
		trail.calls++;
		trail.seenIrq = irqType;
		trail.seenChannel = channel;
	});

	regs.ISR |= ADC_ISR_AWD3;
	adapter.IrqHandler();

	EXPECT(calls == 1);
	EXPECT(seenIrq == ADCAdapterG4::Irq::Watchdog);
	EXPECT(seenChannel == 3);
	EXPECT((regs.ISR & ADC_ISR_AWD3) == 0U);
}



// DisableWatchdog(2) turns off watchdog 2 and its interrupt and leaves watchdog 1 on.
void TestDisableWatchdogTwoLeavesOthers() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFFF;
	parameters.number = 1;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	parameters.number = 2;
	parameters.high = 0xFF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	EXPECT(adapter.DisableWatchdog(2) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT((regs.IER & ADC_IER_AWD2IE) == 0U);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) != 0U);
	EXPECT((regs.IER & ADC_IER_AWD1IE) != 0U);
}



// AbortWatchDog turns all three watchdogs and their interrupts off.
void TestAbortWatchDogDisablesAllThree() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFF;
	for (uint8 number = 1; number <= 3; number++) {
		parameters.number = number;
		if (number == 1) {
			parameters.high = 0xFFF;
		} else {
			parameters.high = 0xFF;
		}
		EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	}

	adapter.AbortWatchDog();
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) == 0U);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT(regs.AWD3CR == 0U);
	EXPECT((regs.IER & (ADC_IER_AWD1IE | ADC_IER_AWD2IE | ADC_IER_AWD3IE)) == 0U);
}


// Enabling the sampling event sets the end-of-sampling interrupt, and disabling it clears the interrupt (RM0440 section 21.4.23).
void TestSetSamplingEventEnablesAndDisablesInterrupt() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);

	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::ok);
	EXPECT((regs.IER & ADC_IER_EOSMPIE) != 0U);

	EXPECT(adapter.SetSamplingEvent(false) == ResultStatus::ok);
	EXPECT((regs.IER & ADC_IER_EOSMPIE) == 0U);
}



// The end-of-sampling interrupt calls onInterrupt with Irq::Sampling and channel 0, and clears the flag.
void TestSamplingInterruptReportsSampling() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::ok);
	// The callback writes into one trail, which it captures by reference: a Callback::Function holds two pointers' worth of state.
	struct InterruptTrail {
		int calls = 0;
		ADCAdapterG4::Irq seenIrq = ADCAdapterG4::Irq::Conversion;
		uint8 seenChannel = 0xFF;
	};
	InterruptTrail trail;
	int& calls = trail.calls;
	ADCAdapterG4::Irq& seenIrq = trail.seenIrq;
	uint8& seenChannel = trail.seenChannel;
	adapter.SetOnInterrupt([&trail](ADCAdapterG4::Irq irqType, uint8 channel) {
		trail.calls++;
		trail.seenIrq = irqType;
		trail.seenChannel = channel;
	});

	regs.ISR |= ADC_ISR_EOSMP;
	adapter.IrqHandler();

	EXPECT(calls == 1);
	EXPECT(seenIrq == ADCAdapterG4::Irq::Sampling);
	EXPECT(seenChannel == 0);
	EXPECT((regs.ISR & ADC_ISR_EOSMP) == 0U);
}



// AbortSampling turns the end-of-sampling interrupt off.
void TestAbortSamplingDisablesInterrupt() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::ok);

	adapter.AbortSampling();
	EXPECT((regs.IER & ADC_IER_EOSMPIE) == 0U);
}



// Watchdog 2 at 6 bits: the thresholds are left shifted by 2 into DATA[11:4]. The low of 4 goes to LT8 0x10 and the high of 60
// to HT8 0xF0. The default high, FullScale, is 63, so HT8 is 0xFC.
void TestWatchdogTwoSixBitRoundTrip() {
	ResetCase();
	ResolutionAdapterG4 six(&regs, ADCAdapterG4::Resolution::B6);
	ADCAdapterG4::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.low = 4;
	parameters.high = 60;
	EXPECT(six.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.TR2 == ((0xF0U << 16) | 0x10U));

	parameters.low = 0;
	parameters.high = ADCAdapterG4::WatchdogParameters::FullScale;
	EXPECT(six.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.TR2 == (0xFCU << 16));
}



// The default parameters are accepted on each of the three watchdogs. Their high is FullScale, the top of the 12-bit range.
void TestWatchdogDefaultParametersAreAccepted() {
	for (uint8 number = 1; number <= 3; number++) {
		ResetCase();
		ADCAdapterG4 adapter(&regs);
		ADCAdapterG4::WatchdogParameters parameters;
		parameters.number = number;

		EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	}
}



// AbortWatchDog stops the watchdogs and leaves the overrun interrupt alone.
void TestAbortWatchDogLeavesOverrunInterrupt() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	LL_ADC_EnableIT_OVR(&regs);
	ADCAdapterG4::WatchdogParameters parameters;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	adapter.AbortWatchDog();
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) == 0U);
	EXPECT((regs.IER & ADC_IER_OVRIE) != 0U);
}


// The probe reads the operation state that the port keeps, which the public API does not show.
class WatchdogProbeG4 : public ADCAdapterG4 {
public:
	WatchdogProbeG4(ADC_TypeDef *adc): ADCAdapterG4(adc) { }

	ResultStatus OperationState() const {
		return state;
	}
};



// One conversion of a continuous read: the end-of-conversion flag is set, the data register holds the sample, and the handler reads it.
void FeedContinuousSampleG4(ADCAdapterG4 &adapter, ADC_TypeDef &adc, uint32 sample) {
	adc.ISR |= ADC_ISR_EOC;
	adc.DR = sample;
	adapter.IrqHandler();
}



// Watchdog 1 set on a continuous interrupt read of one rank. CFGR AWD1EN is written only while ADSTART = 0 (RM0440 section 21.7.4), so
// the group is stopped once (ADSTP, section 21.4.17), the bits are written, and the group is started again once (section 21.4.15). The
// read keeps its state and its buffer position; the one conversion during the gap is lost.
void TestWatchdogOneKeepsContinuousRegularReadRunning() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq irqType, uint8) {
		if (irqType == ADCAdapterG4::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSampleG4(adapter, regs, 0x111);
	FeedContinuousSampleG4(adapter, regs, 0x222);
	FeedContinuousSampleG4(adapter, regs, 0x333);
	EXPECT(conversions == 0);

	uint32 startsBefore = simRegularStarts;
	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) != 0U);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1SGL) != 0U);
	EXPECT(((regs.CFGR >> ADC_CFGR_AWD1CH_Pos) & 0x1FU) == 3U);
	EXPECT((regs.IER & ADC_IER_AWD1IE) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
	// One window: one stop of the regular group, and one start of it.
	EXPECT(simRegularStops == 1U);
	EXPECT(simRegularStarts - startsBefore == 1U);

	FeedContinuousSampleG4(adapter, regs, 0x444);
	EXPECT(conversions == 1);
	EXPECT(buffer[0] == 0x111);
	EXPECT(buffer[1] == 0x222);
	EXPECT(buffer[2] == 0x333);
	EXPECT(buffer[3] == 0x444);
}



// Watchdog 2 on a continuous read: AWD2CR takes the channel bit only while ADSTART = 0 and JADSTART = 0 (RM0440 section 21.7.19),
// so the group is stopped and started again around the write, and the interrupt enable (section 21.7.2) follows the same way.
void TestWatchdogTwoOnContinuousRegularReadWritesMaskAndRestarts() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSampleG4(adapter, regs, 0x111);

	uint32 startsBefore = simRegularStarts;
	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.number = 2;
	watchdog.channel = 3;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == (1U << 3));
	EXPECT((regs.IER & ADC_IER_AWD2IE) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
	// One window for AWD2CR and the interrupt enable, and the thresholds in it: one stop and one start of the regular group.
	EXPECT(simRegularStops == 1U);
	EXPECT(simRegularStarts - startsBefore == 1U);
}



// Watchdog 1 disabled on a continuous read: CFGR AWD1EN and the interrupt enable are cleared with the group stopped and started again.
void TestDisableWatchdogOneOnContinuousRegularReadKeepsReadRunning() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq irqType, uint8) {
		if (irqType == ADCAdapterG4::Irq::Conversion) {
			conversions++;
		}
	});
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	FeedContinuousSampleG4(adapter, regs, 0x111);
	FeedContinuousSampleG4(adapter, regs, 0x222);
	FeedContinuousSampleG4(adapter, regs, 0x333);

	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::ok);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) == 0U);
	EXPECT((regs.IER & ADC_IER_AWD1IE) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);

	FeedContinuousSampleG4(adapter, regs, 0x444);
	EXPECT(conversions == 1);
	EXPECT(buffer[0] == 0x111);
	EXPECT(buffer[1] == 0x222);
	EXPECT(buffer[2] == 0x333);
	EXPECT(buffer[3] == 0x444);
}



// A stop that does not complete ends the write with timeout: the bits are not written, the read is abandoned (state ready), and the
// hardware keeps ADSTART = 1 after ADSTP (RM0440 section 21.4.17).
void TestWatchdogOneReturnsTimeoutAndAbandonsReadWhenStopHangs() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	simStopCompletes = false;
	adapter.SetTimeout(20);
	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::timeout);
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) == 0U);
	EXPECT(regs.TR1 == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::ready);
}



// A watchdog write on a running injected group: AWD2CR needs ADSTART = 0 and JADSTART = 0 (RM0440 section 21.7.19), so the injected
// group is stopped (JADSTP, section 21.4.17) and started again with JADSTART (section 21.4.15). The regular group is not touched.
void TestWatchdogTwoOnRunningInjectedGroupStopsAndStartsAgain() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);

	uint32 injectedStartsBefore = simInjectedStarts;
	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.number = 2;
	watchdog.channel = 3;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT(regs.AWD2CR == (1U << 3));
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);
	EXPECT((regs.CR & ADC_CR_JADSTP) == 0U);
	// One window: the injected group is stopped once and started once. The regular group is idle, so it is not touched.
	EXPECT(simInjectedStops == 1U);
	EXPECT(simInjectedStarts - injectedStartsBefore == 1U);
	EXPECT(simRegularStops == 0U);
}



// A write whose bits already hold the wanted value writes nothing, so a running group is not stopped.
void TestWatchdogOneWithMatchingBitsLeavesContinuousReadAlone() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTP) == 0U);
	EXPECT(simRegularStops == 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// The thresholds of an enabled watchdog change on the fly (RM0440 section 21.4.10). The channel and the enables are the same, so no
// restricted bit changes: the read of two ranks keeps running, nothing is stopped, and the new thresholds are held.
void TestThresholdsOnlyUpdateDuringContinuousReadStopsNothing() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 }, { 2, 1000 } }) == ResultStatus::ok);

	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.low = 0x100;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	watchdog.high = 0xD00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);
	EXPECT(((regs.TR1 >> 16) & 0xFFFU) == 0xD00U);
	EXPECT((regs.TR1 & 0xFFFU) == 0x100U);
	EXPECT(simRegularStops == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// A restricted watchdog write on a read of two ranks is refused with busy, and nothing is written, the thresholds included. A stop
// resets the scan sequence (RM0440 section 21.4.17), so the data would be misaligned after the restart.
void TestRestrictedWatchdogWriteRefusedOnTwoRankRead() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 }, { 2, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	uint32 cfgrBefore = regs.CFGR;
	uint32 ierBefore = regs.IER;
	uint32 tr1Before = regs.TR1;
	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.channel = 3;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::busy);
	EXPECT(regs.CFGR == cfgrBefore);
	EXPECT(regs.IER == ierBefore);
	EXPECT(regs.TR1 == tr1Before);

	ADCAdapterG4::WatchdogParameters second;
	second.number = 2;
	second.channel = 3;
	EXPECT(adapter.SetWatchdog(second) == ResultStatus::busy);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT(regs.TR2 == 0U);

	EXPECT(simRegularStops == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// WriteDmaRequest with a running injected group: DMACFG and DMAEN need ADSTART = 0 and JADSTART = 0 (RM0440 section 21.7.4). The
// injected group is stopped once (JADSTP) and started again, the request bits are cleared, and the regular group is idle, so it is
// not stopped.
void TestDmaRequestWithRunningInjectedGroupStopsOnlyInjected() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	regs.CFGR |= ADC_CFGR_DMAEN;
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);

	uint32 injectedStartsBefore = simInjectedStarts;
	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);
	EXPECT((regs.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == 0U);
	EXPECT(simInjectedStops == 1U);
	EXPECT(simInjectedStarts - injectedStartsBefore == 1U);
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);
	EXPECT(simRegularStops == 0U);
}



// A watchdog write whose injected stop does not finish, after its regular stop: nothing is written, the regular group that this call
// stopped is started again, and the call returns timeout. The read keeps running.
void TestWatchdogTwoInjectedStopTimeoutAfterRegularStopWritesNothing() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);

	simInjectedStopCompletes = false;
	adapter.SetTimeout(20);
	uint32 regularStartsBefore = simRegularStarts;
	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.number = 2;
	watchdog.channel = 3;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::timeout);
	EXPECT(regs.AWD2CR == 0U);
	EXPECT(regs.TR2 == 0U);
	EXPECT((regs.IER & ADC_IER_AWD2IE) == 0U);
	EXPECT(simRegularStops == 1U);
	EXPECT(simRegularStarts - regularStartsBefore == 1U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}



// A regular group with an external trigger takes the rising edge in CFGR EXTEN, and the async read sets ADSTART, so the
// hardware trigger is honoured (RM0440 section 21.4.15).
void TestRegularExternalTriggerArmsAndAsyncReadStarts() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };

	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);

	EXPECT((regs.CFGR & ADC_CFGR_EXTEN_Msk) == LL_ADC_REG_TRIG_EXT_RISING);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
}



// A software-triggered group clears EXTEN and its async read starts at once.
void TestRegularSoftwareAsyncReadStartsNow() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };

	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);

	EXPECT((regs.CFGR & ADC_CFGR_EXTEN_Msk) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
}


// A continuous interrupt read on a hardware trigger keeps ADSTART set (RM0440 section 21.4.15). AbortRegular stops it, so ADSTART and
// ADSTP are clear and the next trigger edge converts nothing (section 21.4.18).
void TestAbortRegularStopsHardwareContinuousReadSoNextTriggerConvertsNothing() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq irqType, uint8) {
		if (irqType == ADCAdapterG4::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(SimHardwareTriggerEvent(&regs));
	FeedContinuousSampleG4(adapter, regs, 0x111);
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
// returns, ADSTART and ADSTP are clear (RM0440 sections 21.4.15 and 21.4.17).
void TestHardwareTriggeredSynchronousReadLeavesGroupStopped() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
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
// stops it before it returns timeout (RM0440 sections 21.4.15 and 21.4.17). A trigger that comes later converts nothing.
void TestSynchronousReadTimeoutOnHardwareTriggerStopsGroup() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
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



// A single interrupt read on a hardware trigger: the last conversion sets ADSTP and does not wait, since the millisecond tick may not
// advance in an interrupt. The interrupt only reads the status, so the stop is still pending after it (ADSTP = 1) and it made at most two
// status reads. The stop completes two polls later. The next read start waits for it, then starts, without stopping the group again.
void TestSingleInterruptReadOnHardwareTriggerSetsStopWithoutWaiting() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq irqType, uint8) {
		if (irqType == ADCAdapterG4::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);
	simStopPollsToFinish = 2;
	EXPECT(SimHardwareTriggerEvent(&regs));

	uint32 pollsBeforeInterrupt = simRegularStatusPolls;
	FeedContinuousSampleG4(adapter, regs, 0x456);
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



// A software-triggered single interrupt read: the hardware clears ADSTART at the end of the sequence (RM0440 section 21.4.15), so the
// last conversion finds nothing running and issues no ADSTP.
void TestSoftwareSingleInterruptReadIssuesNoStop() {
	ResetCase();
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint32 conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq irqType, uint8) {
		if (irqType == ADCAdapterG4::Irq::Conversion) {
			conversions++;
		}
	});

	uint16 buffer[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 1) == ResultStatus::ok);
	SimEndRegularSequence(&regs);
	FeedContinuousSampleG4(adapter, regs, 0x789);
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
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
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
	WatchdogProbeG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	ADCAdapterG4::WatchdogParameters watchdog;
	watchdog.high = 0xE00;
	EXPECT(adapter.SetWatchdog(watchdog) == ResultStatus::ok);

	adapter.AbortWatchDog();
	EXPECT((regs.CFGR & ADC_CFGR_AWD1EN) == 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(adapter.OperationState() == ResultStatus::busy);
}


} // namespace


// A regular group reconfigured after a finished read takes effect. The read enables the ADC and leaves it enabled, so the
// configuration must write its fields with the setters, which need only ADSTART = 0 (RM0440 section 21.4.10), not LL_ADC_REG_Init,
// which needs ADEN = 0.
void TestReconfigureAfterFinishedReadTakesEffect() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Single;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 sample = 0;
	EXPECT(adapter.ReadArray(&sample, 1) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);

	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 2, 1000 } }) == ResultStatus::ok);
	EXPECT((regs.CFGR & ADC_CFGR_CONT) != 0U);
}



// A regular configuration during a continuous read is refused with busy and writes nothing. ADSTART = 1 is a read in progress, so the
// group is not reconfigured under it (RM0440 section 21.4.10). After AbortRegular the same configuration is accepted.
void TestConfigRegularGroupRefusedWhileContinuousReadRuns() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);

	ADC_TypeDef before = regs;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 2, 5000 } }) == ResultStatus::busy);
	EXPECT(regs.SQR1 == before.SQR1);
	EXPECT(regs.SMPR1 == before.SMPR1);
	EXPECT(regs.SMPR2 == before.SMPR2);
	EXPECT(regs.DIFSEL == before.DIFSEL);
	EXPECT(regs.CFGR == before.CFGR);
	EXPECT(regs.CR == before.CR);

	adapter.AbortRegular();
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 2, 5000 } }) == ResultStatus::ok);
	EXPECT(((regs.SQR1 >> 6) & 0x1FU) == 2U);
}



// A regular configuration while an injected conversion runs is refused with busy: the sampling times (SMPR) need JADSTART = 0 (RM0440
// section 21.7.6), and so does the injected sequence (JSQR, section 21.7.16). The regular fields and the DIFSEL bits are not written.
void TestConfigRegularGroupRefusedWhileInjectedConversionRuns() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 3, 1000 } }) == ResultStatus::ok);
	simConversionCompletes = false;
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);

	ADC_TypeDef before = regs;
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 5000 } }) == ResultStatus::busy);
	EXPECT(regs.SMPR1 == before.SMPR1);
	EXPECT(regs.SQR1 == before.SQR1);
	EXPECT(regs.CFGR == before.CFGR);
}



// A configuration of the injected group while an injected conversion runs is refused with busy, and nothing is written.
void TestConfigInjectedGroupRefusedWhileInjectedConversionRuns() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 3, 1000 } }) == ResultStatus::ok);
	simConversionCompletes = false;
	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_JADSTART) != 0U);

	ADC_TypeDef before = regs;
	EXPECT(adapter.ConfigInjectedGroup({ { 7, 1000 } }) == ResultStatus::busy);
	EXPECT(regs.JSQR == before.JSQR);
	EXPECT(regs.SMPR1 == before.SMPR1);
}



// A configuration of the injected group while a continuous regular read runs is refused with busy, and nothing is written. ADSTART = 1
// is a read in progress, and the sampling times (SMPR) need ADSTART = 0 and JADSTART = 0 (RM0440 section 21.7.6). After AbortRegular the
// same call is accepted.
void TestConfigInjectedGroupRefusedWhileContinuousReadRuns() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);

	ADC_TypeDef before = regs;
	EXPECT(adapter.ConfigInjectedGroup({ { 7, 10000 } }) == ResultStatus::busy);
	EXPECT(regs.JSQR == before.JSQR);
	EXPECT(regs.SMPR1 == before.SMPR1);
	EXPECT(regs.SMPR2 == before.SMPR2);
	EXPECT(regs.CR == before.CR);

	adapter.AbortRegular();
	EXPECT((regs.CR & ADC_CR_ADSTART) == 0U);
	EXPECT(adapter.ConfigInjectedGroup({ { 7, 10000 } }) == ResultStatus::ok);
	EXPECT(((regs.JSQR >> 9) & 0x1FU) == 7U);
	EXPECT(regs.SMPR1 != before.SMPR1);
}



// The two-argument configuration of the injected group is refused the same way while a continuous regular read runs: the trigger is not
// stored, and the sampling times and JSQR are not written. The trigger stored before the read is still the one used after AbortRegular.
void TestConfigInjectedGroupWithTriggerRefusedWhileContinuousReadRuns() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::InjectedParameters stored;
	stored.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigInjectedGroup(stored, { { 1, 1000 } }) == ResultStatus::ok);

	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADSTART) != 0U);

	ADCAdapterG4::InjectedParameters refused;
	refused.triggerSource = ADCAdapterG4::TriggerSourceOption { 5U };
	ADC_TypeDef before = regs;
	EXPECT(adapter.ConfigInjectedGroup(refused, { { 7, 10000 } }) == ResultStatus::busy);
	EXPECT(regs.JSQR == before.JSQR);
	EXPECT(regs.SMPR1 == before.SMPR1);
	EXPECT(regs.SMPR2 == before.SMPR2);
	EXPECT(regs.CR == before.CR);

	adapter.AbortRegular();
	EXPECT(adapter.ConfigInjectedGroup({ { 7, 10000 } }) == ResultStatus::ok);
	EXPECT(((regs.JSQR >> 2) & 0x1FU) == 3U);

	EXPECT(adapter.ConfigInjectedGroup(refused, { { 7, 10000 } }) == ResultStatus::ok);
	EXPECT(((regs.JSQR >> 2) & 0x1FU) == 5U);
	EXPECT(regs.SMPR1 != before.SMPR1);
}



// DIFSEL is written only when a channel changes mode. A channel already single-ended is not written, even with the ADC enabled, which
// a finished read leaves (RM0440 section 21.7.21).
void TestRegularReconfigureWithEnabledAdcWritesNoDifsel() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 sample = 0;
	EXPECT(adapter.ReadArray(&sample, 1) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);

	simDifselWrites = 0;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 2, 1000 } }) == ResultStatus::ok);
	EXPECT(simDifselWrites == 0U);
}



// A channel that is differential must change to single-ended, and that needs ADEN = 0 (RM0440 section 21.7.21). With the ADC enabled the
// configuration is refused with busy, and DIFSEL is left as it is. The ADC is not disabled.
void TestRegularChannelNeedingDifselChangeRefusedWhileAdcEnabled() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	regs.DIFSEL = (1U << 2);
	uint16 sample = 0;
	EXPECT(adapter.ReadArray(&sample, 1) == ResultStatus::ok);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);

	ADC_TypeDef before = regs;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 2, 1000 } }) == ResultStatus::busy);
	EXPECT(regs.DIFSEL == before.DIFSEL);
	EXPECT((regs.CR & ADC_CR_ADEN) != 0U);
}



int main() {
	TestConfigRegularGroupRefusedWhileContinuousReadRuns();
	TestConfigRegularGroupRefusedWhileInjectedConversionRuns();
	TestConfigInjectedGroupRefusedWhileInjectedConversionRuns();
	TestConfigInjectedGroupRefusedWhileContinuousReadRuns();
	TestConfigInjectedGroupWithTriggerRefusedWhileContinuousReadRuns();
	TestRegularReconfigureWithEnabledAdcWritesNoDifsel();
	TestRegularChannelNeedingDifselChangeRefusedWhileAdcEnabled();
	TestReconfigureAfterFinishedReadTakesEffect();
	TestAbortRegularStopsHardwareContinuousReadSoNextTriggerConvertsNothing();
	TestHardwareTriggeredSynchronousReadLeavesGroupStopped();
	TestSynchronousReadTimeoutOnHardwareTriggerStopsGroup();
	TestSingleInterruptReadOnHardwareTriggerSetsStopWithoutWaiting();
	TestSoftwareSingleInterruptReadIssuesNoStop();
	TestAbortRegularIgnoresStopThatNeverFinishes();
	TestAbortWatchDogKeepsOneRankContinuousReadBusy();
	TestInjectedGroupOfTwoFillsRanksInOrder();
	TestInjectedGroupOfOneFillsFirstSlot();
	TestInjectedGroupRefusesFifthChannel();
	TestInjectedStartWithSoftwareTriggerStartsConversion();
	TestInjectedStartWithExternalTriggerArmsIt();
	TestReadInjectedReturnsRankData();
	TestReadInjectedGroupCopiesRanks();
	TestReadInjectedGroupTimesOutWhenGroupNeverEnds();
	TestInjectedInterruptReportsEndAndLeavesRegularDataAlone();
	TestAbortInjectedDisablesEndInterrupt();
	TestWatchdogRefusesNumberOutsideThree();
	TestWatchdogRefusesLowAboveHigh();
	TestWatchdogOneRefusesThresholdAboveTwelveBits();
	TestWatchdogTwoRefusesInexactEdgesAtTwelveBits();
	TestWatchdogTwoAcceptsExactEdgesAtTwelveBits();
	TestWatchdogOneEightBitThresholdsAreResultUnits();
	TestWatchdogOneSetsChannelAndEnables();
	TestWatchdogOneAllChannelsClearsSingleChannelBit();
	TestWatchdogTwoChannelIsOneBitOfMask();
	TestWatchdogThreeAllChannelsSetsFullMask();
	TestWatchdogRefusesChannelAboveEighteen();
	TestWatchdogInterruptReportsNumber();
	TestDisableWatchdogTwoLeavesOthers();
	TestAbortWatchDogDisablesAllThree();
	TestWatchdogTwoSixBitRoundTrip();
	TestWatchdogDefaultParametersAreAccepted();
	TestAbortWatchDogLeavesOverrunInterrupt();
	TestWatchdogOneKeepsContinuousRegularReadRunning();
	TestWatchdogTwoOnContinuousRegularReadWritesMaskAndRestarts();
	TestDisableWatchdogOneOnContinuousRegularReadKeepsReadRunning();
	TestWatchdogOneReturnsTimeoutAndAbandonsReadWhenStopHangs();
	TestWatchdogTwoOnRunningInjectedGroupStopsAndStartsAgain();
	TestWatchdogOneWithMatchingBitsLeavesContinuousReadAlone();
	TestThresholdsOnlyUpdateDuringContinuousReadStopsNothing();
	TestRestrictedWatchdogWriteRefusedOnTwoRankRead();
	TestDmaRequestWithRunningInjectedGroupStopsOnlyInjected();
	TestWatchdogTwoInjectedStopTimeoutAfterRegularStopWritesNothing();
	TestRegularExternalTriggerArmsAndAsyncReadStarts();
	TestRegularSoftwareAsyncReadStartsNow();
	TestSetSamplingEventEnablesAndDisablesInterrupt();
	TestSamplingInterruptReportsSampling();
	TestAbortSamplingDisablesInterrupt();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G4 ADC checks passed\n");
	return 0;
}
