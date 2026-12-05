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
}



// The injected group of one or two channels: JL holds the length minus one, and rank r takes JSQr, so the channels fill
// the first slots (RM0440 section 21.7.16).
void TestInjectedGroupOfTwoFillsRanksInOrder() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 3, 1000 }, { 7, 1000 } }) == ResultStatus::ok);
	EXPECT((regs.JSQR & ADC_JSQR_JL_MASK) == 1U);
	EXPECT(((regs.JSQR >> 9) & 0x1FU) == 3U);
	EXPECT(((regs.JSQR >> 15) & 0x1FU) == 7U);
}



// A group of one channel is JL = 0 with the channel in JSQ1.
void TestInjectedGroupOfOneFillsFirstSlot() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);

	EXPECT(adapter.ConfigInjectedGroup({ { 5, 1000 } }) == ResultStatus::ok);
	EXPECT((regs.JSQR & ADC_JSQR_JL_MASK) == 0U);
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



// An external trigger is armed: its source goes to JSQR JEXTSEL, the edge to JEXTEN, and no software start is made.
void TestInjectedStartWithExternalTriggerArmsIt() {
	ResetCase();
	ADCAdapterG4 adapter(&regs);
	ADCAdapterG4::InjectedParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };

	EXPECT(adapter.ConfigInjectedGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);
	EXPECT(adapter.StartInjected() == ResultStatus::ok);

	EXPECT(((regs.JSQR >> 2) & 0x1FU) == 3U);
	EXPECT((regs.JSQR & ADC_JSQR_JEXTEN_MASK) == LL_ADC_INJ_TRIG_EXT_RISING);
	EXPECT((regs.CR & ADC_CR_JADSTART) == 0U);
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
	int calls = 0;
	uint16 seen = 0;
	uint8 seenChannel = 0xFF;
	ADCAdapterG4::Irq seenIrq = ADCAdapterG4::Irq::Conversion;
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq irqType, uint8 channel) {
		calls++;
		seenIrq = irqType;
		seenChannel = channel;
		seen = adapter.ReadInjected(1).Value();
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


} // namespace


int main() {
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

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G4 ADC checks passed\n");
	return 0;
}
