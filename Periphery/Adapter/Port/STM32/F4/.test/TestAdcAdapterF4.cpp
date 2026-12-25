#include <VHAL.h>
#include <Stm32F4AdcSim.h>
#include <Adapter/Port/STM32/F4/AdcAdapterF4.h>
#include <cstdio>
#include <span>


// Host tests for the F4 ADC adapter: the size a read must have to hold one result. The register model is in
// shim/Stm32F4AdcSim.h.


namespace {


int failureCount = 0;

ADC_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcAdapterF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)


void ResetCase() {
	regs = ADC_TypeDef();
	simConversionCompletes = true;
	simSoftwareStarts = 0;
}


// The adapter with a chosen resolution. The resolution is protected in the adapter, so the test sets it through this subclass.
class ResolutionAdapter : public AdcAdapterF4 {
public:
	ResolutionAdapter(ADC_TypeDef *adc, Resolution resolutionValue): AdcAdapterF4(adc) {
		parameters.resolution = resolutionValue;
	}
};


// The blocking read already refuses a size that holds no result. It is the reference for the asynchronous read.
void TestBlockingReadRefusesSizeBelowOneResult() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	uint8 buffer[1] = { 0 };

	EXPECT(adapter.ReadArray<uint8>(buffer, 1) == ResultStatus::invalidParameter);
}



// At 12-bit resolution one result takes two bytes. A one-byte buffer holds no result, so the read is refused before a
// conversion can write past the buffer.
void TestAsyncReadRefusesSizeBelowOneResult() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	uint8 buffer[2] = { 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 1) == ResultStatus::invalidParameter);
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
}


// The conversion never ends, so the wait for the end-of-conversion flag runs out its timeout and the read gives up. The wait
// counts its ticks in flag reads, so the tick moved by at least the timeout.
void TestBlockingReadTimesOutWhenConversionNeverEnds() {
	ResetCase();
	simConversionCompletes = false;
	AdcAdapterF4 adapter(&regs);
	adapter.SetTimeout(20);
	uint8 buffer[2] = { 0, 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


// A blocking read stores a 12-bit result as two bytes, the low byte first.
void TestBlockingReadStoresTwelveBitResultLowByteFirst() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	uint8 buffer[2] = { 0, 0 };
	regs.DR = 0x0ABC;

	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(buffer[0] == 0xBC);
	EXPECT(buffer[1] == 0x0A);
}


// A blocking read stores an 8-bit result as one byte, the low byte of the result.
void TestBlockingReadStoresEightBitResult() {
	ResetCase();
	ResolutionAdapter adapter(&regs, AdcAdapterF4::Resolution::B8);
	uint8 buffer[1] = { 0 };
	regs.DR = 0x00C3;

	EXPECT(adapter.ReadArray<uint8>(buffer, 1) == ResultStatus::ok);
	EXPECT(buffer[0] == 0xC3);
}


// The interrupt path stores a 12-bit result the same way: two bytes, the low byte first. The simulator's software start sets the
// end-of-conversion flag, so the test calls the interrupt handler by hand.
void TestInterruptReadStoresTwelveBitResultLowByteFirst() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	uint8 buffer[2] = { 0, 0 };
	regs.DR = 0x0ABC;

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	adapter.IrqHandler();
	EXPECT(buffer[0] == 0xBC);
	EXPECT(buffer[1] == 0x0A);
}


// The interrupt path stores an 8-bit result as one byte.
void TestInterruptReadStoresEightBitResult() {
	ResetCase();
	ResolutionAdapter adapter(&regs, AdcAdapterF4::Resolution::B8);
	uint8 buffer[1] = { 0 };
	regs.DR = 0x00C3;

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 1) == ResultStatus::ok);
	adapter.IrqHandler();
	EXPECT(buffer[0] == 0xC3);
}


// The injected group of one or two channels is right-aligned in JSQR: a group of two takes the slots JSQ3 and JSQ4
// (RM0383 section 11.12.12). JL holds the number of conversions minus one.
void TestInjectedGroupOfTwoFillsLastSlots() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 3, 1000 }, { 7, 1000 } }) == ResultStatus::ok);
	EXPECT(((regs.JSQR >> 20) & 3U) == 1U);
	EXPECT(((regs.JSQR >> 10) & 0x1FU) == 3U);
	EXPECT(((regs.JSQR >> 15) & 0x1FU) == 7U);
}



// A group of one channel takes only JSQ4 (RM0383 section 11.12.12).
void TestInjectedGroupOfOneFillsLastSlot() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 5, 1000 } }) == ResultStatus::ok);
	EXPECT(((regs.JSQR >> 20) & 3U) == 0U);
	EXPECT(((regs.JSQR >> 15) & 0x1FU) == 5U);
}



// The injected group has four ranks at most, so a fifth channel is refused.
void TestInjectedGroupRefusesFifthChannel() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 0, 1000 }, { 1, 1000 }, { 2, 1000 }, { 3, 1000 }, { 4, 1000 } }) == ResultStatus::invalidParameter);
}



// With the default parameters the trigger is software, so StartInjected sets JSWSTART and enables the end-of-sequence interrupt.
void TestInjectedStartWithSoftwareTriggerStartsConversion() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);

	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	EXPECT((regs.CR2 & ADC_CR2_JSWSTART) != 0U);
	EXPECT((regs.CR1 & ADC_CR1_JEOCIE) != 0U);
}



// An external trigger is armed: its source goes to CR2 JEXTSEL, the edge to CR2 JEXTEN, and no software start is made.
void TestInjectedStartWithExternalTriggerArmsIt() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::InjectedParameters parameters;
	parameters.triggerSource = AdcAdapterF4::TriggerSourceOption { 3U };

	EXPECT(adapter.ConfigInjectedGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);

	EXPECT(((regs.CR2 >> 16) & 0xFU) == 3U);
	EXPECT((regs.CR2 & ADC_CR2_JEXTEN_Msk) == LL_ADC_INJ_TRIG_EXT_RISING);
	EXPECT((regs.CR2 & ADC_CR2_JSWSTART) == 0U);
}



// ReadInjected returns the JDR of the rank. Ranks 1 to 4 are valid; any other rank is refused.
void TestReadInjectedReturnsRankData() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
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
	AdcAdapterF4 adapter(&regs);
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
	AdcAdapterF4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	adapter.SetTimeout(20);
	uint16 buffer[1] = { 0 };

	EXPECT(adapter.ReadInjectedGroup(std::span<uint16>(buffer, 1)) == ResultStatus::timeout);
}



// The adapter that exposes the regular data it stores, so a test can see whether an interrupt touched it.
class ProbeAdapterF4 : public AdcAdapterF4 {
public:
	ProbeAdapterF4(ADC_TypeDef *adc): AdcAdapterF4(adc) { }

	uint16 LastData() const {
		return lastData;
	}
};



// The end of an injected group calls onInterrupt with the injected source, and the callback reads the rank through
// ReadInjected. The regular data register is not read: the injected interrupt used to store DR into lastData.
void TestInjectedInterruptReportsEndAndLeavesRegularDataAlone() {
	ResetCase();
	ProbeAdapterF4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	regs.DR = 0xDEAD;
	regs.JDR[0] = 0x0123;
	// The callback writes into one trail, and captures it with the adapter by reference: a Callback::Function holds two pointers' worth of state.
	struct InterruptTrail {
		int calls = 0;
		uint16 seen = 0;
		uint8 seenChannel = 0xFF;
		AdcAdapterF4::Irq seenIrq = AdcAdapterF4::Irq::Conversion;
	};
	InterruptTrail trail;
	int& calls = trail.calls;
	uint16& seen = trail.seen;
	uint8& seenChannel = trail.seenChannel;
	AdcAdapterF4::Irq& seenIrq = trail.seenIrq;
	adapter.SetOnInterrupt([&trail, &adapter](AdcAdapterF4::Irq irqType, uint8 channel) {
		trail.calls++;
		trail.seenIrq = irqType;
		trail.seenChannel = channel;
		trail.seen = adapter.ReadInjected(1).Value();
	});

	EXPECT(adapter.StartInjected() == ResultStatus::ok);
	regs.SR |= ADC_SR_JEOC;
	adapter.IrqHandler();

	EXPECT(calls == 1);
	EXPECT(seenIrq == AdcAdapterF4::Irq::Injected);
	EXPECT(seenChannel == 0);
	EXPECT(seen == 0x0123);
	EXPECT(adapter.LastData() == 0);
	EXPECT((regs.CR1 & ADC_CR1_JEOCIE) == 0U);
}



// AbortInjected stops the end-of-sequence interrupt that StartInjected enabled.
void TestAbortInjectedDisablesEndInterrupt() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	EXPECT(adapter.ConfigInjectedGroup({ { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);

	adapter.AbortInjected();
	EXPECT((regs.CR1 & ADC_CR1_JEOCIE) == 0U);
}


// The watchdog number is 1: the F4 has one analog watchdog.
void TestWatchdogRefusesNumberTwo() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.number = 2;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(adapter.DisableWatchdog(2) == ResultStatus::invalidParameter);
}



// A low threshold above the high threshold is refused.
void TestWatchdogRefusesLowAboveHigh() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.low = 0x800;
	parameters.high = 0x100;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
}



// The thresholds are 12 bits (RM0383 section 11.3.7), so 0x1000 cannot be held and is refused. The default high threshold 0xFFFF
// is refused for the same reason, so a caller sets high explicitly.
// 0x1000 is above the 12-bit range, the top of which is FullScale, so it is refused and writes nothing.
void TestWatchdogRefusesThresholdAboveTwelveBits() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.high = 0x1000;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.HTR == 0U);
}



// A single channel: the thresholds go to HTR and LTR, the channel to CR1 AWDCH, the single-channel bit is set, and the watchdog
// and its interrupt are enabled.
void TestWatchdogSetWritesThresholdsAndSingleChannel() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.channel = 5;
	parameters.low = 0x100;
	parameters.high = 0xE00;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.HTR == 0xE00U);
	EXPECT(regs.LTR == 0x100U);
	EXPECT((regs.CR1 & ADC_CR1_AWDCH) == 5U);
	EXPECT((regs.CR1 & ADC_CR1_AWDSGL) != 0U);
	EXPECT((regs.CR1 & ADC_CR1_AWDEN) != 0U);
	EXPECT((regs.CR1 & ADC_CR1_AWDIE) != 0U);
}



// All channels: the single-channel bit is cleared, so the watchdog guards every regular channel (RM0383 Table 40).
void TestWatchdogAllChannelsClearsSingleChannelBit() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFFF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT((regs.CR1 & ADC_CR1_AWDSGL) == 0U);
	EXPECT((regs.CR1 & ADC_CR1_AWDEN) != 0U);
}



// The F4 injects channels 0 to 18 (RM0383 section 11.3.7): channel 19 is refused.
void TestWatchdogRefusesChannelAboveEighteen() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.channel = 19;
	parameters.high = 0xFFF;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::invalidParameter);
}



// The watchdog interrupt calls onInterrupt with the watchdog source and its number, and clears the flag.
void TestWatchdogInterruptReportsNumber() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.allChannels = true;
	parameters.high = 0xFFF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	// The callback writes into one trail, which it captures by reference: a Callback::Function holds two pointers' worth of state.
	struct InterruptTrail {
		int calls = 0;
		uint8 seenChannel = 0xFF;
		AdcAdapterF4::Irq seenIrq = AdcAdapterF4::Irq::Conversion;
	};
	InterruptTrail trail;
	int& calls = trail.calls;
	uint8& seenChannel = trail.seenChannel;
	AdcAdapterF4::Irq& seenIrq = trail.seenIrq;
	adapter.SetOnInterrupt([&trail](AdcAdapterF4::Irq irqType, uint8 channel) {
		trail.calls++;
		trail.seenIrq = irqType;
		trail.seenChannel = channel;
	});

	regs.SR |= ADC_SR_AWD;
	adapter.IrqHandler();

	EXPECT(calls == 1);
	EXPECT(seenIrq == AdcAdapterF4::Irq::Watchdog);
	EXPECT(seenChannel == 1);
	EXPECT((regs.SR & ADC_SR_AWD) == 0U);
}



// DisableWatchdog turns the watchdog and its interrupt off.
void TestDisableWatchdogClearsEnableAndInterrupt() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.high = 0xFFF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	EXPECT(adapter.DisableWatchdog(1) == ResultStatus::ok);
	EXPECT((regs.CR1 & ADC_CR1_AWDEN) == 0U);
	EXPECT((regs.CR1 & ADC_CR1_AWDIE) == 0U);
}



// AbortWatchDog turns the watchdog and its interrupt off as well.
void TestAbortWatchDogClearsEnableAndInterrupt() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.high = 0xFFF;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	adapter.AbortWatchDog();
	EXPECT((regs.CR1 & ADC_CR1_AWDEN) == 0U);
	EXPECT((regs.CR1 & ADC_CR1_AWDIE) == 0U);
}





// The F4 has no end-of-sampling flag or interrupt (RM0383 section 11.12.1 and Table 44), so the sampling event is refused.
void TestSetSamplingEventRefusedOnF4() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);

	EXPECT(adapter.SetSamplingEvent(true) == ResultStatus::notSupported);
	EXPECT(adapter.SetSamplingEvent(false) == ResultStatus::notSupported);
}


// The common registers are shared by all ADCs. A prescaler and an internal path that the BSP has set stay.
void TestSetParametersKeepsThePrescalerOfTheBsp() {
	ResetCase();
	simAdcCommon.CCR = ADC_CCR_TSVREFE | ADC_CCR_ADCPRE;
	AdcAdapterF4 adapter(&regs);

	static_cast<void>(adapter.SetParameters(AdcAdapterF4::Parameters()));

	EXPECT(simAdcCommon.CCR == (ADC_CCR_TSVREFE | ADC_CCR_ADCPRE));
}


// The reset value of the prescaler becomes a division by 4, and the internal path is not touched.
void TestSetParametersReplacesTheResetPrescaler() {
	ResetCase();
	simAdcCommon.CCR = ADC_CCR_TSVREFE;
	AdcAdapterF4 adapter(&regs);

	static_cast<void>(adapter.SetParameters(AdcAdapterF4::Parameters()));

	EXPECT(simAdcCommon.CCR == (ADC_CCR_TSVREFE | LL_ADC_CLOCK_SYNC_PCLK_DIV4));
}



class ResolutionAdapterF4 : public AdcAdapterF4 {
public:
	ResolutionAdapterF4(ADC_TypeDef *adc, Resolution resolutionValue): AdcAdapterF4(adc) {
		parameters.resolution = resolutionValue;
	}
};



// The default parameters are accepted. Their high is FullScale, the top of the 12-bit range, so HTR is 0xFFF.
void TestWatchdogDefaultParametersAreAccepted() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::WatchdogParameters parameters;

	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.HTR == 0xFFFU);
	EXPECT(regs.LTR == 0U);
}



// At 8 bits the thresholds are 8-bit results, right aligned, and FullScale is 255. The F4 compares before alignment, so
// the register takes the value as it is.
void TestWatchdogEightBitThresholdsAreResultUnits() {
	ResetCase();
	ResolutionAdapterF4 eight(&regs, AdcAdapterF4::Resolution::B8);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.low = 10;
	parameters.high = 200;

	EXPECT(eight.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.HTR == 200U);
	EXPECT(regs.LTR == 10U);

	parameters.high = 0xFFFF;
	EXPECT(eight.SetWatchdog(parameters) == ResultStatus::ok);
	EXPECT(regs.HTR == 0xFFU);
}



// At 8 bits a high above 255 is refused, and nothing is written.
void TestWatchdogRefusesThresholdAboveResolution() {
	ResetCase();
	ResolutionAdapterF4 eight(&regs, AdcAdapterF4::Resolution::B8);
	AdcAdapterF4::WatchdogParameters parameters;
	parameters.high = 256;

	EXPECT(eight.SetWatchdog(parameters) == ResultStatus::invalidParameter);
	EXPECT(regs.HTR == 0U);
}



// AbortWatchDog stops the watchdog and leaves the overrun interrupt alone.
void TestAbortWatchDogLeavesOverrunInterrupt() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	LL_ADC_EnableIT_OVR(&regs);
	AdcAdapterF4::WatchdogParameters parameters;
	EXPECT(adapter.SetWatchdog(parameters) == ResultStatus::ok);

	adapter.AbortWatchDog();
	EXPECT((regs.CR1 & ADC_CR1_AWDEN) == 0U);
	EXPECT((regs.CR1 & ADC_CR1_OVRIE) != 0U);
}


// The external regular trigger (RM0383 11.6, EXTEN bits 29:28): an asynchronous read with one arms the rising edge, which is the only
// edge the adapter has, and the event then completes the read. The end of the group clears EXTEN, so no later event converts.
void TestAsyncExternalTriggerReadArmsRisingEdgeAndEventCompletes() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);

	uint8 buffer[2] = { 0, 0 };
	int conversionCalls = 0;
	adapter.SetOnInterrupt([&](AdcAdapterF4::Irq, uint8) {
		conversionCalls++;
	});

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);
	EXPECT(conversionCalls == 0);

	EXPECT(SimRegularTriggerEvent(&regs, 0x456U));
	adapter.IrqHandler();

	EXPECT(conversionCalls == 1);
	EXPECT(buffer[0] == 0x56);
	EXPECT(buffer[1] == 0x04);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == 0U);
	EXPECT(!SimRegularTriggerEvent(&regs, 0x789U));
}


// AbortRegular clears the EXTEN that the read armed, so an event after the abort converts nothing.
void TestAbortRegularClearsExternalTrigger() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);

	uint8 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);

	adapter.AbortRegular();
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == 0U);
	EXPECT(!SimRegularTriggerEvent(&regs, 0x456U));
}


// A blocking read with an external trigger is armed while it waits, a trigger event during the wait completes it, and EXTEN is clear
// once the read returns.
void TestBlockingExternalTriggerReadCompletesOnEventAndDisarms() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);

	simExternalEventAfterFlagReads = 3;
	simExternalEventValue = 0x0ABCU;
	uint8 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(buffer[0] == 0xBC);
	EXPECT(buffer[1] == 0x0A);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == 0U);
}


// A blocking read with an external trigger that gets no event ends by its timeout, and it still clears EXTEN.
void TestBlockingExternalTriggerReadDisarmsAfterTimeout() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);
	adapter.SetTimeout(2);

	uint8 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::timeout);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == 0U);
}


// A group configured with an external source starts nothing by SWSTART: the read arms EXTEN, and the event does the conversion. The
// setters take the source (LL_ADC_REG_Init and LL_ADC_REG_SetTriggerSource, stm32f4xx_ll_adc.h 2156), so this is what the part does.
void TestExternalSourceReadArmsWithoutSoftwareStart() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);

	uint8 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);
	EXPECT(simSoftwareStarts == 0);
}


// A second read re-arms EXTEN after the first one ended with an event, and the second event converts again.
void TestSecondExternalReadRearms() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);

	uint8 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(SimRegularTriggerEvent(&regs, 0x111U));
	adapter.IrqHandler();
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == 0U);

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);
	EXPECT(SimRegularTriggerEvent(&regs, 0x222U));
	adapter.IrqHandler();
	EXPECT(buffer[0] == 0x22);
	EXPECT(simSoftwareStarts == 0);
}


// A software group is started by SWSTART and never armed, so EXTEN stays 00 for the read.
void TestSoftwareReadStartsBySwstart() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Software;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);

	uint8 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(simSoftwareStarts == 1);
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == 0U);
}


// A continuous interrupt read never ends by itself, so EXTEN stays armed after an event until AbortRegular clears it.
void TestContinuousInterruptReadStaysArmedUntilAbort() {
	ResetCase();
	AdcAdapterF4 adapter(&regs);
	AdcAdapterF4::RegularParameters regular;
	regular.triggerSource = AdcAdapterF4::TriggerSource::Timer1Channel1;
	regular.continuousMode = AdcAdapterF4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 3, 0 } }) == ResultStatus::ok);

	uint8 buffer[2] = { 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(SimRegularTriggerEvent(&regs, 0x333U));
	adapter.IrqHandler();
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);

	adapter.AbortRegular();
	EXPECT((regs.CR2 & ADC_CR2_EXTEN) == 0U);
}


} // namespace


int main() {
	TestExternalSourceReadArmsWithoutSoftwareStart();
	TestSecondExternalReadRearms();
	TestSoftwareReadStartsBySwstart();
	TestContinuousInterruptReadStaysArmedUntilAbort();
	TestAsyncExternalTriggerReadArmsRisingEdgeAndEventCompletes();
	TestAbortRegularClearsExternalTrigger();
	TestBlockingExternalTriggerReadCompletesOnEventAndDisarms();
	TestBlockingExternalTriggerReadDisarmsAfterTimeout();
	TestBlockingReadRefusesSizeBelowOneResult();
	TestAsyncReadRefusesSizeBelowOneResult();
	TestBlockingReadTimesOutWhenConversionNeverEnds();
	TestBlockingReadStoresTwelveBitResultLowByteFirst();
	TestBlockingReadStoresEightBitResult();
	TestInterruptReadStoresTwelveBitResultLowByteFirst();
	TestInterruptReadStoresEightBitResult();
	TestInjectedGroupOfTwoFillsLastSlots();
	TestInjectedGroupOfOneFillsLastSlot();
	TestInjectedGroupRefusesFifthChannel();
	TestInjectedStartWithSoftwareTriggerStartsConversion();
	TestInjectedStartWithExternalTriggerArmsIt();
	TestReadInjectedReturnsRankData();
	TestReadInjectedGroupCopiesRanks();
	TestReadInjectedGroupTimesOutWhenGroupNeverEnds();
	TestInjectedInterruptReportsEndAndLeavesRegularDataAlone();
	TestAbortInjectedDisablesEndInterrupt();
	TestWatchdogRefusesNumberTwo();
	TestWatchdogRefusesLowAboveHigh();
	TestWatchdogRefusesThresholdAboveTwelveBits();
	TestWatchdogSetWritesThresholdsAndSingleChannel();
	TestWatchdogAllChannelsClearsSingleChannelBit();
	TestWatchdogRefusesChannelAboveEighteen();
	TestWatchdogInterruptReportsNumber();
	TestDisableWatchdogClearsEnableAndInterrupt();
	TestAbortWatchDogClearsEnableAndInterrupt();
	TestSetSamplingEventRefusedOnF4();
	TestWatchdogDefaultParametersAreAccepted();
	TestWatchdogEightBitThresholdsAreResultUnits();
	TestWatchdogRefusesThresholdAboveResolution();
	TestAbortWatchDogLeavesOverrunInterrupt();
	TestSetParametersKeepsThePrescalerOfTheBsp();
	TestSetParametersReplacesTheResetPrescaler();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all ADC checks passed\n");
	return 0;
}
