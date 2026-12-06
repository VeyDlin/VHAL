#include <VHAL.h>
#include <Stm32F1TimSim.h>
#include <Adapter/Port/STM32/F1/TIMAdapterF1.h>
#include <cstdio>
#include <vector>


// Host tests of the F1 timer adapter on the timer register model of shim/Stm32F1TimSim.h. They check the input capture
// registers of each channel, the refusal of both-edge capture on every channel (RM0008 14.4.9 and 15.4.9), the refusals that run before any
// write, the interrupt refusals of the general and basic timers, the main output enable, and the events of the flags.


namespace {


int failureCount = 0;

std::vector<uint8> inputEvents;
std::vector<uint8> outputEvents;
int updateEvents = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapterF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	simTim1 = TIM_TypeDef();
	simTim2 = TIM_TypeDef();
	simTim6 = TIM_TypeDef();
	simTim8 = TIM_TypeDef();
	SimResetTimDeInit();
	inputEvents.clear();
	outputEvents.clear();
	updateEvents = 0;
}


void WireEvents(TIMAdapterF1 &adapter) {
	adapter.onInputCaptureEvent = [](uint8 channel) {
		inputEvents.push_back(channel);
	};
	adapter.onOutputCompareEvent = [](uint8 channel) {
		outputEvents.push_back(channel);
	};
	adapter.onUpdateEvent = []() {
		updateEvents++;
	};
}


// One channel's input capture parameters. The prescaler and the filter are raw LL values, as the F4 adapter takes them.
TIMAdapterF1::InputCaptureParameters Capture(
	TIMAdapterF1::ChannelOption channel,
	uint32 prescaler,
	uint32 filter,
	TIMAdapterF1::InputPolarity polarity,
	TIMAdapterF1::InputSelection selection
) {
	TIMAdapterF1::InputCaptureParameters params;
	params.channel = channel;
	params.prescaler = TIMAdapterF1::InputPrescalerOption(prescaler);
	params.filter = TIMAdapterF1::InputFilterOption(filter);
	params.remapping = TIMAdapterF1::InputRemappingOption(0);
	params.polarity = polarity;
	params.selection = selection;
	return params;
}


// Channel 1 is set to direct input, rising edge, no prescaler and no filter: the register values of a plain capture.
void TestChannel1DirectRisingWritesCcmr1() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::ok);

	EXPECT_EQ(simTim1.CCMR1 & TIM_CCMR1_CC1S, TIM_CCMR1_CC1S_0);
	EXPECT_EQ(simTim1.CCMR1 & TIM_CCMR1_IC1PSC, 0);
	EXPECT_EQ(simTim1.CCMR1 & TIM_CCMR1_IC1F, 0);
	EXPECT_EQ(simTim1.CCER & (TIM_CCER_CC1P | TIM_CCER_CC1NP), 0);
}



// The prescaler, the filter and the TRC select of channel 1 are written to the byte of CCMR1 that belongs to it.
void TestChannel1PrescalerFilterAndSelection() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV8,
		LL_TIM_IC_FILTER_FDIV4_N8,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::TRC
	) }) == ResultStatus::ok);

	EXPECT_EQ(simTim1.CCMR1 & TIM_CCMR1_CC1S, TIM_CCMR1_CC1S);
	EXPECT_EQ(simTim1.CCMR1 & TIM_CCMR1_IC1PSC, TIM_CCMR1_IC1PSC);
	EXPECT_EQ(simTim1.CCMR1 & TIM_CCMR1_IC1F, TIM_CCMR1_IC1F_2 | TIM_CCMR1_IC1F_1 | TIM_CCMR1_IC1F_0);
}



// The polarity call writes CCxP. Falling sets it, and rising clears it, for the channel that is given.
void TestPolarityBitsPerChannel() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Falling,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::ok);

	EXPECT_EQ(simTim1.CCER & TIM_CCER_CC1P, TIM_CCER_CC1P);
	EXPECT_EQ(simTim1.CCER & TIM_CCER_CC1NP, 0);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C3,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::ok);

	EXPECT_EQ(simTim1.CCER & TIM_CCER_CC3P, 0);
	EXPECT_EQ(simTim1.CCER & TIM_CCER_CC1P, TIM_CCER_CC1P);
}



// Channel 2 is the high byte of CCMR1: its indirect select is CC2S = 2 at bit 9.
void TestChannel2UsesHighByteOfCcmr1() {
	ResetCase();
	TIMAdapterF1 adapter(TIM2, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C2,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::Indirect
	) }) == ResultStatus::ok);

	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_CC2S, TIM_CCMR1_CC1S_1 << 8);
	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_CC1S, 0);
}



// Channels 3 and 4 are the bytes of CCMR2 on the advanced timer.
void TestChannels3And4UseCcmr2() {
	ResetCase();
	TIMAdapterF1 adapter(TIM8, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({
		Capture(TIMAdapterF1::Channel::C3, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterF1::InputPolarity::Rising, TIMAdapterF1::InputSelection::Direct),
		Capture(TIMAdapterF1::Channel::C4, LL_TIM_ICPSC_DIV2, LL_TIM_IC_FILTER_FDIV1, TIMAdapterF1::InputPolarity::Rising, TIMAdapterF1::InputSelection::TRC)
	}) == ResultStatus::ok);

	EXPECT_EQ(simTim8.CCMR2 & TIM_CCMR2_CC3S, TIM_CCMR1_CC1S_0);
	EXPECT_EQ(simTim8.CCMR2 & TIM_CCMR2_CC4S, TIM_CCMR1_CC1S << 8);
	EXPECT_EQ(simTim8.CCMR2 & (TIM_CCMR1_IC1PSC << 8), TIM_CCMR1_IC1PSC_0 << 8);
	EXPECT_EQ(simTim8.CCMR1, 0);
}



// The advanced timer has no both-edge input on F1: RM0008 section 14.4.9 gives CCxNP only the complementary output meaning, so
// both edges on channel 1 are refused and no CCER bit is written.
void TestBothEdgeRefusedOnAdvancedTimerChannel1() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::RisingFalling,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::notSupported);

	EXPECT_EQ(simTim1.CCER, 0);
	EXPECT_EQ(simTim1.CCMR1, 0);
}



// Channel 4 of the advanced timer is refused the same way, so both edges are refused on every channel.
void TestBothEdgeRefusedOnChannel4() {
	ResetCase();
	TIMAdapterF1 adapter(TIM8, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C4,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::RisingFalling,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::notSupported);

	EXPECT_EQ(simTim8.CCER, 0);
	EXPECT_EQ(simTim8.CCMR2, 0);
}



// A general purpose timer has no both-edge input either (RM0008 section 15.4.9 reserves the CCxNP bits). The refusal leaves the
// register of the channel as it was.
void TestBothEdgeRefusedOnGeneralTimer() {
	ResetCase();
	TIMAdapterF1 adapter(TIM2, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::RisingFalling,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::notSupported);

	EXPECT_EQ(simTim2.CCER, 0);
	EXPECT_EQ(simTim2.CCMR1, 0);
}



// The list is checked before the first write: a valid entry in front of a refused one is not written either.
void TestRefusedEntryWritesNothingOfTheList() {
	ResetCase();
	TIMAdapterF1 adapter(TIM2, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({
		Capture(TIMAdapterF1::Channel::C1, LL_TIM_ICPSC_DIV8, LL_TIM_IC_FILTER_FDIV1, TIMAdapterF1::InputPolarity::Falling, TIMAdapterF1::InputSelection::Direct),
		Capture(TIMAdapterF1::Channel::C2, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterF1::InputPolarity::RisingFalling, TIMAdapterF1::InputSelection::Direct)
	}) == ResultStatus::notSupported);

	EXPECT_EQ(simTim2.CCMR1, 0);
	EXPECT_EQ(simTim2.CCER, 0);
}



// The pins are remapped in AFIO, which the adapter does not write. A non-zero remapping is refused and writes nothing.
void TestNonZeroRemappingIsRefused() {
	ResetCase();
	TIMAdapterF1 adapter(TIM2, 72000000U);
	TIMAdapterF1::InputCaptureParameters params = Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::Direct
	);
	params.remapping = TIMAdapterF1::InputRemappingOption(0x2);

	EXPECT(adapter.ConfigInputCaptureParameters({ params }) == ResultStatus::notSupported);
	EXPECT_EQ(simTim2.CCMR1, 0);
}



// Channel 2 as an input: its flag is an input event when CC2S selects an input, and an output event when it selects none.
void TestCapture2EventFollowsCc2Flag() {
	ResetCase();
	TIMAdapterF1 adapter(TIM2, 72000000U);
	WireEvents(adapter);
	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C2,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::ok);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::CaptureCompare2 }) == ResultStatus::ok);

	simTim2.SR |= TIM_SR_CC2IF;
	adapter.IrqHandler();

	EXPECT_EQ(inputEvents.size(), 1);
	EXPECT_EQ(outputEvents.size(), 0);
	EXPECT_EQ(simTim2.SR & TIM_SR_CC2IF, 0);
}



// Channel 4 as an output: the flag is an output event, and the channel 1 flag is never channel 4's event.
void TestCompare4EventWhenChannel4IsOutput() {
	ResetCase();
	TIMAdapterF1 adapter(TIM8, 72000000U);
	WireEvents(adapter);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::CaptureCompare4 }) == ResultStatus::ok);

	simTim8.SR |= TIM_SR_CC4IF;
	adapter.IrqHandler();

	EXPECT_EQ(outputEvents.size(), 1);
	EXPECT_EQ(inputEvents.size(), 0);
	if (!outputEvents.empty()) {
		EXPECT_EQ(outputEvents[0], 4);
	}
}



// A basic timer has no channels: the output compare, the input capture and the channel interrupts are refused.
void TestBasicTimerRefusesChannels() {
	ResetCase();
	TIMAdapterF1 adapter(TIM6, 72000000U);

	TIMAdapterF1::OutputCompareParameters compare;
	compare.channel = TIMAdapterF1::Channel::C1;
	compare.mode = TIMAdapterF1::OutputCompare::Pwm;
	EXPECT(adapter.ConfigOutputCompareParameters({ compare }) == ResultStatus::notSupported);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::notSupported);

	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::CaptureCompare1 }) == ResultStatus::notSupported);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Trigger }) == ResultStatus::notSupported);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Break }) == ResultStatus::notSupported);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Commutation }) == ResultStatus::notSupported);
	EXPECT_EQ(simTim6.DIER, 0);
	EXPECT_EQ(simTim6.CCMR1, 0);
	EXPECT_EQ(simTim6.CCER, 0);
}



// The update interrupt is the only one the basic timer has, and it enables and calls back.
void TestBasicTimerUpdateEventIsDelivered() {
	ResetCase();
	TIMAdapterF1 adapter(TIM6, 72000000U);
	WireEvents(adapter);

	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Update }) == ResultStatus::ok);
	EXPECT_EQ(simTim6.DIER & TIM_DIER_UIE, TIM_DIER_UIE);

	simTim6.SR |= TIM_SR_UIF;
	adapter.IrqHandler();

	EXPECT_EQ(updateEvents, 1);
	EXPECT_EQ(simTim6.SR & TIM_SR_UIF, 0);
}



// The general purpose timer has the trigger and the channel interrupts, but no break or commutation.
void TestGeneralTimerRefusesBreakAndCommutation() {
	ResetCase();
	TIMAdapterF1 adapter(TIM2, 72000000U);

	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Trigger, TIMAdapterF1::Interrupt::CaptureCompare3 }) == ResultStatus::ok);
	EXPECT_EQ(simTim2.DIER & (TIM_DIER_TIE | TIM_DIER_CC3IE), TIM_DIER_TIE | TIM_DIER_CC3IE);

	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Break }) == ResultStatus::notSupported);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Commutation }) == ResultStatus::notSupported);
	EXPECT_EQ(simTim2.DIER & (TIM_DIER_BIE | TIM_DIER_COMIE), 0);
}



// The advanced timer has the break and commutation interrupts, and disabling them clears the enables.
void TestAdvancedTimerEnablesBreakAndCommutation() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Break, TIMAdapterF1::Interrupt::Commutation }) == ResultStatus::ok);
	EXPECT_EQ(simTim1.DIER & (TIM_DIER_BIE | TIM_DIER_COMIE), TIM_DIER_BIE | TIM_DIER_COMIE);

	EXPECT(adapter.DisableInterrupt({ TIMAdapterF1::Interrupt::Break }) == ResultStatus::ok);
	EXPECT_EQ(simTim1.DIER & TIM_DIER_BIE, 0);
	EXPECT_EQ(simTim1.DIER & TIM_DIER_COMIE, TIM_DIER_COMIE);
}



// A value outside the interrupt table is refused, not reported as ok.
void TestUnknownInterruptIsRefused() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::InterruptOption(42) }) == ResultStatus::notSupported);
	EXPECT_EQ(simTim1.DIER, 0);
}



// The main output enable is set on the advanced timer only, when its outputs are configured.
void TestMainOutputEnabledOnAdvancedTimerOnly() {
	ResetCase();
	TIMAdapterF1 advanced(TIM1, 72000000U);
	TIMAdapterF1 general(TIM2, 72000000U);

	TIMAdapterF1::OutputCompareParameters compare;
	compare.channel = TIMAdapterF1::Channel::C1;
	compare.mode = TIMAdapterF1::OutputCompare::Pwm;
	EXPECT(advanced.ConfigOutputCompareParameters({ compare }) == ResultStatus::ok);
	EXPECT(general.ConfigOutputCompareParameters({ compare }) == ResultStatus::ok);

	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, TIM_BDTR_MOE);
	EXPECT_EQ(simTim2.BDTR & TIM_BDTR_MOE, 0);
}



// The clock division is written where the timer has it (CKD), and a basic timer keeps its register and its value.
void TestDivisionIsWrittenOnlyWhereTheTimerHasIt() {
	ResetCase();
	TIMAdapterF1 advanced(TIM1, 72000000U);
	TIMAdapterF1 basic(TIM6, 72000000U);

	advanced.SetDivision(TIMAdapterF1::ClockDivision::D4);
	EXPECT_EQ(simTim1.CR1 & TIM_CR1_CKD, TIM_CR1_CKD_1);
	EXPECT_EQ(advanced.GetClockDivision(), 4);

	basic.SetDivision(TIMAdapterF1::ClockDivision::D4);
	EXPECT_EQ(simTim6.CR1 & TIM_CR1_CKD, 0);
	EXPECT_EQ(basic.GetClockDivision(), 1);
}



// Initialization writes the prescaler, the period and the repetition counter, and turns the preload off.
void TestInitializationWritesCounterRegisters() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);
	simTim1.CR1 = TIM_CR1_ARPE;

	TIMAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	parameters.repetitionCounter = 3;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);

	EXPECT_EQ(simTim1.PSC, 71);
	EXPECT_EQ(simTim1.ARR, 999);
	EXPECT_EQ(simTim1.RCR, 3);
	EXPECT_EQ(simTim1.CR1 & TIM_CR1_ARPE, 0);
}



// The capture value is read from the capture register of its channel.
void TestGetCaptureReadsCaptureRegister() {
	ResetCase();
	TIMAdapterF1 adapter(TIM2, 72000000U);
	simTim2.CCR3 = 12345;

	EXPECT_EQ(adapter.GetCapture(TIMAdapterF1::Channel::C3), 12345);
}



// Toggle output compare is configured on F1: channel 1 gets OC1M = 011 and the list is accepted. The ES096 2.6.3 limit (a
// compare event missed in consecutive counter cycles) is not seen by the adapter, and the wiki page states it.
void TestToggleOutputCompareIsConfigured() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	TIMAdapterF1::OutputCompareParameters compare;
	compare.channel = TIMAdapterF1::Channel::C1;
	compare.mode = TIMAdapterF1::OutputCompare::Toggle;
	compare.compare = 100;
	EXPECT(adapter.ConfigOutputCompareParameters({ compare }) == ResultStatus::ok);

	EXPECT_EQ(simTim1.CCMR1 & (7U << 4U), LL_TIM_OCMODE_TOGGLE);
}



// SetCompareMode() writes the toggle mode to the channel mode register of channel 1 (OC1M = 011).
void TestToggleSetCompareModeIsWritten() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	adapter.SetCompareMode(TIMAdapterF1::Channel::C1, TIMAdapterF1::OutputCompare::Toggle);

	EXPECT_EQ(simTim1.CCMR1 & (7U << 4U), LL_TIM_OCMODE_TOGGLE);
}



// The compare entries are stored at the index of their channel, whatever the order of the list.
void TestParametersAreReadBackByChannel() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	TIMAdapterF1::OutputCompareParameters c3;
	c3.channel = TIMAdapterF1::Channel::C3;
	c3.mode = TIMAdapterF1::OutputCompare::Pwm;
	c3.compare = 300;

	TIMAdapterF1::OutputCompareParameters c1;
	c1.channel = TIMAdapterF1::Channel::C1;
	c1.mode = TIMAdapterF1::OutputCompare::Toggle;
	c1.compare = 100;

	EXPECT(adapter.ConfigOutputCompareParameters({ c3, c1 }) == ResultStatus::ok);

	EXPECT_EQ(adapter.GetOutputCompareParameters(TIMAdapterF1::Channel::C1).compare, 100);
	EXPECT_EQ(adapter.GetOutputCompareParameters(TIMAdapterF1::Channel::C3).compare, 300);
}



// A single-edge capture on the advanced timer writes CCxP only. No input capture ever sets a CCxNP bit, so the complementary
// bits stay clear across both channels.
void TestSingleEdgeNeverSetsComplementaryBits() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Falling,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::ok);
	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterF1::Channel::C2,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterF1::InputPolarity::Rising,
		TIMAdapterF1::InputSelection::Direct
	) }) == ResultStatus::ok);

	EXPECT_EQ(simTim1.CCER & (TIM_CCER_CC1P | TIM_CCER_CC1NP), TIM_CCER_CC1P);
	EXPECT_EQ(simTim1.CCER & (TIM_CCER_CC2P | TIM_CCER_CC2NP), 0);
	EXPECT_EQ(simTim1.CCER & (TIM_CCER_CC1NP | TIM_CCER_CC2NP | TIM_CCER_CC3NP), 0);
}


// Deinitialization stops the counter and disables the interrupts before it resets the timer. Only that timer is reset: the other
// timer keeps its registers.
void TestDeinitializationStopsAndResetsOnlyItsTimer() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);
	TIMAdapterF1 neighbour(TIM2, 36000000U);

	TIMAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(neighbour.SetParameters(parameters) == ResultStatus::ok);
	adapter.EnableCounter(true);
	neighbour.EnableCounter(true);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Update, TIMAdapterF1::Interrupt::CaptureCompare1 }) == ResultStatus::ok);
	EXPECT(neighbour.EnableInterrupt({ TIMAdapterF1::Interrupt::Update }) == ResultStatus::ok);
	uint32 neighbourCr1 = simTim2.CR1;
	uint32 neighbourDier = simTim2.DIER;
	uint32 neighbourArr = simTim2.ARR;

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	EXPECT_EQ(simTimDeInitCalls, 1);
	EXPECT(simTimDeInitTimer == TIM1);
	EXPECT(simTimDeInitCounterRan == false);
	EXPECT_EQ(simTimDeInitInterrupts, 0);
	EXPECT_EQ(simTim1.CR1, 0);
	EXPECT_EQ(simTim1.DIER, 0);
	EXPECT_EQ(simTim1.PSC, 0);
	EXPECT_EQ(simTim1.ARR, 0);

	EXPECT_EQ(simTim2.CR1, neighbourCr1);
	EXPECT_EQ(simTim2.DIER, neighbourDier);
	EXPECT_EQ(simTim2.ARR, neighbourArr);
	EXPECT((simTim2.CR1 & TIM_CR1_CEN) != 0);
}


void TestDeinitializedTimerRefusesConfigurationUntilSetParameters() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	TIMAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	TIMAdapterF1::OutputCompareParameters compare;
	compare.channel = TIMAdapterF1::Channel::C1;
	compare.mode = TIMAdapterF1::OutputCompare::Toggle;
	compare.compare = 100;

	uint32 pscBefore = simTim1.PSC;
	EXPECT(adapter.SetPrescaler(5) == ResultStatus::noInit);
	EXPECT(adapter.ConfigOutputCompareParameters({ compare }) == ResultStatus::noInit);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Update }) == ResultStatus::noInit);
	EXPECT(adapter.DisableInterrupt({ TIMAdapterF1::Interrupt::Update }) == ResultStatus::noInit);
	EXPECT_EQ(simTim1.PSC, pscBefore);

	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(adapter.SetPrescaler(5) == ResultStatus::ok);
	EXPECT_EQ(simTim1.PSC, 5);
	EXPECT(adapter.ConfigOutputCompareParameters({ compare }) == ResultStatus::ok);
	EXPECT_EQ(simTim1.CCMR1 & 0x70U, LL_TIM_OCMODE_TOGGLE);
}


// The hooks run in order: before, the port's part, then the after-hook, which sees the adapter already deinitialized. A failing
// before-hook changes nothing.
void TestHooksRunInOrderAndAFailingBeforeHookChangesNothing() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	TIMAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	adapter.EnableCounter(true);

	adapter.beforePeripheryDeinitialization = []() { return ResultStatus::busy; };
	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simTimDeInitCalls, 0);
	EXPECT((simTim1.CR1 & TIM_CR1_CEN) != 0);
	EXPECT(adapter.EnableInterrupt({ TIMAdapterF1::Interrupt::Update }) == ResultStatus::ok);

	uint32 trace = 0;
	adapter.beforePeripheryDeinitialization = [&trace]() {
		trace = simTimDeInitCalls == 0 ? 1 : 9;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&trace, &adapter]() {
		trace = (simTimDeInitCalls == 1 && adapter.SetPrescaler(1) == ResultStatus::noInit) ? 2 : 8;
		return ResultStatus::ok;
	};
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(trace, 2);
	EXPECT_EQ(simTimDeInitCalls, 1);
}


// When the vendor reset fails, the adapter keeps its state and does not run the after-hook.
void TestResetErrorKeepsTheStateAndTheAfterHook() {
	ResetCase();
	TIMAdapterF1 adapter(TIM1, 72000000U);

	TIMAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	int afterCount = 0;
	adapter.afterPeripheryDeinitialization = [&afterCount]() {
		afterCount++;
		return ResultStatus::ok;
	};

	simTimDeInitFails = true;
	EXPECT(adapter.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(adapter.SetPrescaler(3) == ResultStatus::ok);
}


// A never-initialized timer has nothing to turn off. An initialized one is turned off by its destructor, and a deinitialized one is
// not turned off again.
void TestDestructorDeinitializesOnlyAnInitializedTimer() {
	ResetCase();

	{
		TIMAdapterF1 idle(TIM2, 36000000U);
	}
	EXPECT_EQ(simTimDeInitCalls, 0);

	TIMAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	{
		TIMAdapterF1 adapter(TIM2, 36000000U);
		EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	}
	EXPECT_EQ(simTimDeInitCalls, 1);
	EXPECT(simTimDeInitTimer == TIM2);

	{
		TIMAdapterF1 adapter(TIM2, 36000000U);
		EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
		EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simTimDeInitCalls, 2);
}


}


int main() {
	TestChannel1DirectRisingWritesCcmr1();
	TestChannel1PrescalerFilterAndSelection();
	TestPolarityBitsPerChannel();
	TestChannel2UsesHighByteOfCcmr1();
	TestChannels3And4UseCcmr2();
	TestBothEdgeRefusedOnAdvancedTimerChannel1();
	TestBothEdgeRefusedOnChannel4();
	TestBothEdgeRefusedOnGeneralTimer();
	TestRefusedEntryWritesNothingOfTheList();
	TestNonZeroRemappingIsRefused();
	TestCapture2EventFollowsCc2Flag();
	TestCompare4EventWhenChannel4IsOutput();
	TestBasicTimerRefusesChannels();
	TestBasicTimerUpdateEventIsDelivered();
	TestGeneralTimerRefusesBreakAndCommutation();
	TestAdvancedTimerEnablesBreakAndCommutation();
	TestUnknownInterruptIsRefused();
	TestMainOutputEnabledOnAdvancedTimerOnly();
	TestDivisionIsWrittenOnlyWhereTheTimerHasIt();
	TestInitializationWritesCounterRegisters();
	TestGetCaptureReadsCaptureRegister();
	TestToggleOutputCompareIsConfigured();
	TestToggleSetCompareModeIsWritten();
	TestParametersAreReadBackByChannel();
	TestSingleEdgeNeverSetsComplementaryBits();
	TestDeinitializationStopsAndResetsOnlyItsTimer();
	TestDeinitializedTimerRefusesConfigurationUntilSetParameters();
	TestHooksRunInOrderAndAFailingBeforeHookChangesNothing();
	TestResetErrorKeepsTheStateAndTheAfterHook();
	TestDestructorDeinitializesOnlyAnInitializedTimer();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all TIM checks passed\n");
	return 0;
}
