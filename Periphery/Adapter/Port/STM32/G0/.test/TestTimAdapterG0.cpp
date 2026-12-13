#include <Protocols/USB/.test/shim/VHAL.h>
#include <Stm32G0TimSim.h>
#include <Adapter/Port/STM32/G0/TIMAdapterG0.h>
#include <cstdio>


// Host tests for the G0 timer adapter's input capture: the select, prescaler, filter and polarity of each channel in the CCMR
// and CCER registers, the channels each timer has (RM0444), the refusals, and the read-back of each entry by its channel. The
// register model is in shim/Stm32G0TimSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapterG0.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	simTim1 = TIM_TypeDef();
	simTim2 = TIM_TypeDef();
	simTim14 = TIM_TypeDef();
	simTim15 = TIM_TypeDef();
	simTim16 = TIM_TypeDef();
	simTim17 = TIM_TypeDef();
}


// One channel's input capture parameters. The prescaler and the filter are raw LL values, as the F4 adapter takes them.
TIMAdapterG0::InputCaptureParameters Capture(
	TIMAdapterG0::ChannelOption channel,
	uint32 prescaler,
	uint32 filter,
	TIMAdapterG0::InputPolarity polarity,
	TIMAdapterG0::InputSelection selection
) {
	TIMAdapterG0::InputCaptureParameters params;
	params.channel = channel;
	params.prescaler = TIMAdapterG0::InputPrescalerOption(prescaler);
	params.filter = TIMAdapterG0::InputFilterOption(filter);
	params.remapping = TIMAdapterG0::InputRemappingOption(0);
	params.polarity = polarity;
	params.selection = selection;
	return params;
}


// Channel 1 on TIM2 at the default polarity: direct input, rising edge, no prescaler, no filter.
void TestChannel1DirectRisingIsDefaultEncoding() {
	ResetCase();
	TIMAdapterG0 adapter(TIM2, 64000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterG0::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterG0::InputPolarity::Rising,
		TIMAdapterG0::InputSelection::Direct
	) }) == ResultStatus::ok);

	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_CC1S, TIM_CCMR1_CC1S_0);
	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_IC1PSC, 0);
	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_IC1F, 0);
	EXPECT_EQ(simTim2.CCER & (TIM_CCER_CC1P | TIM_CCER_CC1NP), 0);
}


// The prescaler and the filter of channel 2 are written to its byte of CCMR1, and the select of indirect and TRC inputs.
void TestChannel2PrescalerFilterAndSelection() {
	ResetCase();
	TIMAdapterG0 adapter(TIM2, 64000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterG0::Channel::C2,
		LL_TIM_ICPSC_DIV4,
		LL_TIM_IC_FILTER_FDIV4_N8,
		TIMAdapterG0::InputPolarity::Rising,
		TIMAdapterG0::InputSelection::Indirect
	) }) == ResultStatus::ok);

	// DIV4 is the prescaler value 2 and FDIV4_N8 the filter value 7, in the byte of channel 2 (bits 8 to 15 of CCMR1).
	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_IC2PSC, 2U << 10);
	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_IC2F, 7U << 12);
	EXPECT_EQ(simTim2.CCMR1 & TIM_CCMR1_CC2S, 2U << 8);
}


// The polarity pairs follow RM0444 TIMx_CCER: rising is 00, falling 01, both edges 11. Channel 2 is set to both edges, so
// CC2P and CC2NP are both set, and channel 1 to falling, so CC1P only.
void TestPolarityBitsPerChannel() {
	ResetCase();
	TIMAdapterG0 adapter(TIM2, 64000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({
		Capture(TIMAdapterG0::Channel::C1, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterG0::InputPolarity::Falling, TIMAdapterG0::InputSelection::Direct),
		Capture(TIMAdapterG0::Channel::C2, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterG0::InputPolarity::RisingFalling, TIMAdapterG0::InputSelection::Direct)
	}) == ResultStatus::ok);

	EXPECT_EQ(simTim2.CCER & (TIM_CCER_CC1P | TIM_CCER_CC1NP), TIM_CCER_CC1P);
	EXPECT_EQ(simTim2.CCER & (TIM_CCER_CC2P | TIM_CCER_CC2NP), TIM_CCER_CC2P | TIM_CCER_CC2NP);
}


// A list that starts at channel 3 is read back by channel, and channel 4 follows it.
void TestParametersAreReadBackByChannel() {
	ResetCase();
	TIMAdapterG0 adapter(TIM2, 64000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({
		Capture(TIMAdapterG0::Channel::C3, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterG0::InputPolarity::Falling, TIMAdapterG0::InputSelection::Direct),
		Capture(TIMAdapterG0::Channel::C4, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterG0::InputPolarity::Rising, TIMAdapterG0::InputSelection::Direct)
	}) == ResultStatus::ok);

	EXPECT(adapter.GetInputCaptureParameters(TIMAdapterG0::Channel::C3).polarity == TIMAdapterG0::InputPolarity::Falling);
	EXPECT(adapter.GetInputCaptureParameters(TIMAdapterG0::Channel::C4).polarity == TIMAdapterG0::InputPolarity::Rising);
	EXPECT_EQ(simTim2.CCMR2 & TIM_CCMR2_CC3S, TIM_CCMR1_CC1S_0);
	EXPECT_EQ(simTim2.CCER & TIM_CCER_CC3P, TIM_CCER_CC3P);
	EXPECT_EQ(simTim2.CCER & TIM_CCER_CC4P, 0);
}


// TIM14 has one channel, so channel 2 is refused and nothing is written, not even the valid channel 1 of the same list.
void TestTim14RefusesChannel2AndWritesNothing() {
	ResetCase();
	TIMAdapterG0 adapter(TIM14, 64000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({
		Capture(TIMAdapterG0::Channel::C1, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterG0::InputPolarity::Falling, TIMAdapterG0::InputSelection::Direct),
		Capture(TIMAdapterG0::Channel::C2, LL_TIM_ICPSC_DIV1, LL_TIM_IC_FILTER_FDIV1, TIMAdapterG0::InputPolarity::Rising, TIMAdapterG0::InputSelection::Direct)
	}) == ResultStatus::notSupported);

	EXPECT_EQ(simTim14.CCMR1, 0);
	EXPECT_EQ(simTim14.CCER, 0);
}


// TIM15 has two channels: channel 2 is accepted, channel 3 is refused.
void TestTim15HasTwoChannels() {
	ResetCase();
	TIMAdapterG0 adapter(TIM15, 64000000U);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterG0::Channel::C2,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterG0::InputPolarity::Falling,
		TIMAdapterG0::InputSelection::Direct
	) }) == ResultStatus::ok);
	EXPECT_EQ(simTim15.CCER & TIM_CCER_CC2P, TIM_CCER_CC2P);

	EXPECT(adapter.ConfigInputCaptureParameters({ Capture(
		TIMAdapterG0::Channel::C3,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterG0::InputPolarity::Rising,
		TIMAdapterG0::InputSelection::Direct
	) }) == ResultStatus::notSupported);
}


// A nonzero remapping is not written by this port, so the list is refused and the timer is left as it was.
void TestNonzeroRemappingIsRefused() {
	ResetCase();
	TIMAdapterG0 adapter(TIM2, 64000000U);

	TIMAdapterG0::InputCaptureParameters params = Capture(
		TIMAdapterG0::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterG0::InputPolarity::Rising,
		TIMAdapterG0::InputSelection::Direct
	);
	params.remapping = TIMAdapterG0::InputRemappingOption(1);

	EXPECT(adapter.ConfigInputCaptureParameters({ params }) == ResultStatus::notSupported);
	EXPECT_EQ(simTim2.CCMR1, 0);
	EXPECT_EQ(simTim2.CCER, 0);
}


// Each channel reads back its own capture register.
void TestGetCaptureReadsCaptureRegister() {
	ResetCase();
	TIMAdapterG0 adapter(TIM2, 64000000U);
	simTim2.CCR1 = 1234;
	simTim2.CCR2 = 2345;

	EXPECT_EQ(adapter.GetCapture(TIMAdapterG0::Channel::C1), 1234);
	EXPECT_EQ(adapter.GetCapture(TIMAdapterG0::Channel::C2), 2345);
}


// A probe reads the state that the port keeps, which the public API does not show.
class TimProbeG0 : public TIMAdapterG0 {
public:
	TimProbeG0(TIM_TypeDef *timer, uint32 busClockHz): TIMAdapterG0(timer, busClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


size_t resetsSeenByBeforeHook = 0;
size_t resetsSeenByAfterHook = 0;


// Deinitialization() stops the counter and the interrupts before it resets its own timer. A neighbour timer keeps its registers.
void TestDeinitializationResetsOnlyItsOwnTimer() {
	ResetCase();
	TimProbeG0 timer(TIM2, 64000000U);
	timer.SetParameters({});
	timer.EnableCounter(true);
	timer.EnableInterrupt({ TIMAdapterG0::Interrupt::Update, TIMAdapterG0::Interrupt::CaptureCompare2 });
	simTim14.CCER = 0x1;
	simTim14.CR1 = TIM_CR1_CEN;
	simDeInitCalls.clear();

	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0] == &simTim2);
	EXPECT_EQ(simDeInitDierAtReset, 0);
	EXPECT_EQ(simDeInitCr1AtReset & TIM_CR1_CEN, 0);
	EXPECT_EQ(simTim2.CR1, 0);
	EXPECT_EQ(simTim2.DIER, 0);
	EXPECT_EQ(simTim14.CCER, 1);
	EXPECT_EQ(simTim14.CR1 & TIM_CR1_CEN, TIM_CR1_CEN);
	EXPECT(timer.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call with its status: the counter keeps running, and no reset runs.
void TestFailingBeforeHookLeavesTimerRunning() {
	ResetCase();
	TimProbeG0 timer(TIM2, 64000000U);
	timer.SetParameters({});
	timer.EnableCounter(true);
	simDeInitCalls.clear();
	timer.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(timer.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitCalls.empty());
	EXPECT_EQ(simTim2.CR1 & TIM_CR1_CEN, TIM_CR1_CEN);
	EXPECT(timer.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs while no reset has happened, and the after-hook runs once the reset is done.
void TestHooksRunAroundTheReset() {
	ResetCase();
	TimProbeG0 timer(TIM2, 64000000U);
	timer.SetParameters({});
	simDeInitCalls.clear();
	resetsSeenByBeforeHook = 99;
	resetsSeenByAfterHook = 99;
	timer.beforePeripheryDeinitialization = []() -> ResultStatus {
		resetsSeenByBeforeHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};
	timer.afterPeripheryDeinitialization = []() -> ResultStatus {
		resetsSeenByAfterHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetsSeenByBeforeHook, 0);
	EXPECT_EQ(resetsSeenByAfterHook, 1);
}


// After the call, the operations that return a status return noInit and leave the timer alone. SetParameters() makes them work again.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	TimProbeG0 timer(TIM2, 64000000U);
	timer.SetParameters({});
	EXPECT(timer.Deinitialization() == ResultStatus::ok);

	EXPECT(timer.SetPrescaler(5) == ResultStatus::noInit);
	EXPECT_EQ(simTim2.PSC, 0);
	EXPECT(timer.EnableInterrupt({ TIMAdapterG0::Interrupt::Update }) == ResultStatus::noInit);
	EXPECT_EQ(simTim2.DIER, 0);
	EXPECT(timer.ConfigInputCaptureParameters({ Capture(
		TIMAdapterG0::Channel::C1,
		LL_TIM_ICPSC_DIV1,
		LL_TIM_IC_FILTER_FDIV1,
		TIMAdapterG0::InputPolarity::Rising,
		TIMAdapterG0::InputSelection::Direct
	) }) == ResultStatus::noInit);
	EXPECT_EQ(simTim2.CCMR1, 0);

	EXPECT(timer.SetParameters({}) == ResultStatus::ok);
	EXPECT(timer.SetPrescaler(5) == ResultStatus::ok);
	EXPECT_EQ(simTim2.PSC, 5);
}


// The destructor turns off only a timer that was initialized and not yet deinitialized.
void TestDestructorTurnsOffOnlyAnInitializedTimer() {
	ResetCase();
	simDeInitCalls.clear();
	{
		TIMAdapterG0 neverInitialized(TIM2, 64000000U);
	}
	EXPECT(simDeInitCalls.empty());

	{
		TIMAdapterG0 initialized(TIM2, 64000000U);
		initialized.SetParameters({});
	}
	EXPECT_EQ(simDeInitCalls.size(), 1);

	{
		TIMAdapterG0 deinitialized(TIM2, 64000000U);
		deinitialized.SetParameters({});
		deinitialized.Deinitialization();
	}
	EXPECT_EQ(simDeInitCalls.size(), 2);
}


} // namespace


int main() {
	TestChannel1DirectRisingIsDefaultEncoding();
	TestChannel2PrescalerFilterAndSelection();
	TestPolarityBitsPerChannel();
	TestParametersAreReadBackByChannel();
	TestTim14RefusesChannel2AndWritesNothing();
	TestTim15HasTwoChannels();
	TestNonzeroRemappingIsRefused();
	TestGetCaptureReadsCaptureRegister();
	TestDeinitializationResetsOnlyItsOwnTimer();
	TestFailingBeforeHookLeavesTimerRunning();
	TestHooksRunAroundTheReset();
	TestOperationsReturnNoInitUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedTimer();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 TIM checks passed\n");
	return 0;
}
