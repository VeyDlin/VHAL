#include <VHAL.h>
#include <Stm32G4TimSim.h>
#include <Adapter/Port/STM32/G4/TIMAdapterG4.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 TIM adapter's Deinitialization(): the timer is reset alone, a refused reset keeps the adapter initialized,
// a running counter and its interrupts, DMA requests and channel outputs are stopped before the reset, the hooks run in order,
// the operations that return a status refuse with noInit until SetParameters(), the channel configuration is cleared, and the
// destructor resets an initialized timer only.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


constexpr uint32 busClockHz = 170000000U;


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class TimStateProbe: public TIMAdapterG4 {
public:
	TimStateProbe(TIM_TypeDef *timer): TIMAdapterG4(timer, busClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


void ResetSimulation() {
	simTim1 = TIM_TypeDef{};
	simTim2 = TIM_TypeDef{};
	simTim8 = TIM_TypeDef{};
	simTimDeInitCalls.clear();
	simTimDeInitFails = false;
}


TIMAdapterG4::Parameters ConfiguredParameters(uint16 prescaler) {
	TIMAdapterG4::Parameters value;
	value.prescaler = prescaler;
	value.period = 1000;
	return value;
}


// The reset clears the timer it was given and no other. The neighbour keeps its configuration.
void TestDeinitializationResetsOnlyOwnInstance() {
	ResetSimulation();
	TimStateProbe timer(TIM1);
	TimStateProbe neighbour(TIM8);
	EXPECT(neighbour.SetParameters(ConfiguredParameters(7)) == ResultStatus::ok);
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	TIM_TypeDef neighbourBefore = simTim8;
	simTimDeInitCalls.clear();

	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simTim1.PSC, 0);
	EXPECT_EQ(simTim1.ARR, 0);
	EXPECT_EQ(simTim8.PSC, 7);
	EXPECT_EQ(simTim8.ARR, neighbourBefore.ARR);
	EXPECT_EQ(simTim8.CR1, neighbourBefore.CR1);
	EXPECT_EQ(simTimDeInitCalls.size(), 1);
	EXPECT(simTimDeInitCalls.size() == 1 && simTimDeInitCalls[0].instance == TIM1);
	EXPECT(timer.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(neighbour.State() == IAdapter::PeripheryState::initialized);
}


// The adapter stays initialized when the reset is refused: the call returns error, the after-hook does not run, and the timer
// keeps its configuration. A retry after the refusal succeeds.
void TestRefusedResetReturnsErrorAndKeepsState() {
	ResetSimulation();
	TimStateProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	int afterCount = 0;
	timer.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	simTimDeInitFails = true;

	EXPECT(timer.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(timer.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(simTim1.PSC, 99);
	EXPECT_EQ(simTimDeInitCalls.size(), 1);

	simTimDeInitFails = false;
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(afterCount, 1);
	EXPECT(timer.State() == IAdapter::PeripheryState::deinitialized);
}


// After Deinitialization() every operation that returns a status refuses with noInit, and none of them writes the timer. The next
// SetParameters() makes them work again.
void TestRefusalsReturnNoInitUntilSetParameters() {
	ResetSimulation();
	TimStateProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	simTimDeInitCalls.clear();

	TIMAdapterG4::OutputCompareParameters outputCompare;
	outputCompare.channel = TIMAdapterG4::Channel::C1;
	outputCompare.compare = 1234;
	TIMAdapterG4::InputCaptureParameters inputCapture;
	inputCapture.channel = TIMAdapterG4::Channel::C1;

	EXPECT(timer.SetPrescaler(10) == ResultStatus::noInit);
	EXPECT(timer.ConfigOutputCompareParameters({ outputCompare }) == ResultStatus::noInit);
	EXPECT(timer.ConfigInputCaptureParameters({ inputCapture }) == ResultStatus::noInit);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(TIMAdapterG4::BreakAndDeadTimeParameters()) == ResultStatus::noInit);
	EXPECT(timer.EnableInterrupt({ TIMAdapterG4::Interrupt::Update }) == ResultStatus::noInit);
	EXPECT(timer.DisableInterrupt({ TIMAdapterG4::Interrupt::Update }) == ResultStatus::noInit);
	EXPECT(timer.EnableDMARequest({ TIMAdapterG4::DMARequest::Update }) == ResultStatus::noInit);
	EXPECT(timer.DisableDMARequest({ TIMAdapterG4::DMARequest::Update }) == ResultStatus::noInit);
	EXPECT_EQ(simTim1.PSC, 0);
	EXPECT_EQ(simTim1.DIER, 0);
	EXPECT_EQ(simTim1.CCMR1, 0);
	EXPECT_EQ(simTim1.CCER, 0);
	EXPECT_EQ(simTimDeInitCalls.size(), 0);

	EXPECT(timer.SetParameters(ConfiguredParameters(10)) == ResultStatus::ok);
	EXPECT(timer.State() == IAdapter::PeripheryState::initialized);
	EXPECT(timer.SetPrescaler(10) == ResultStatus::ok);
	EXPECT_EQ(simTim1.PSC, 10);
	EXPECT(timer.EnableInterrupt({ TIMAdapterG4::Interrupt::Update }) == ResultStatus::ok);
	EXPECT((simTim1.DIER & TIM_DIER_UIE) != 0U);
}


// The before-hook runs before the reset, and the after-hook runs after it with the state already deinitialized. A failing
// before-hook changes nothing. A failing after-hook returns its status, and the timer stays reset.
void TestHookOrderAndFailingHooks() {
	ResetSimulation();
	TimStateProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	simTimDeInitCalls.clear();
	int afterCount = 0;

	timer.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::busy; };
	timer.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	EXPECT(timer.Deinitialization() == ResultStatus::busy);
	EXPECT(simTimDeInitCalls.empty());
	EXPECT_EQ(simTim1.PSC, 99);
	EXPECT_EQ(afterCount, 0);
	EXPECT(timer.State() == IAdapter::PeripheryState::initialized);

	std::size_t resetCallsAtBefore = 99;
	timer.beforePeripheryDeinitialization = [&resetCallsAtBefore] () -> ResultStatus {
		resetCallsAtBefore = simTimDeInitCalls.size();
		return ResultStatus::ok;
	};
	// The after hook writes two values into one struct, which its lambda captures with the timer: two pointers, which a Callback::Function holds.
	struct AfterHookValues {
		std::size_t resetCalls = 99;
		IAdapter::PeripheryState state = IAdapter::PeripheryState::notInitialized;
	};
	AfterHookValues values;
	std::size_t& resetCallsAtAfter = values.resetCalls;
	IAdapter::PeripheryState& stateAtAfter = values.state;
	timer.afterPeripheryDeinitialization = [&values, &timer] () -> ResultStatus {
		values.resetCalls = simTimDeInitCalls.size();
		values.state = timer.State();
		return ResultStatus::ok;
	};
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetCallsAtBefore, 0);
	EXPECT_EQ(resetCallsAtAfter, 1);
	EXPECT(stateAtAfter == IAdapter::PeripheryState::deinitialized);

	timer.beforePeripheryDeinitialization = nullptr;
	timer.afterPeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::error; };
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	EXPECT(timer.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(simTim1.PSC, 0);
	EXPECT(timer.State() == IAdapter::PeripheryState::deinitialized);
}


// A running counter, enabled interrupts and DMA requests, and an enabled channel output are stopped before LL_TIM_DeInit(): the
// call sees all of them off.
void TestInFlightWorkIsStoppedBeforeReset() {
	ResetSimulation();
	TimStateProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	timer.EnableCounter(true);
	EXPECT(timer.EnableInterrupt({ TIMAdapterG4::Interrupt::Update, TIMAdapterG4::Interrupt::CaptureCompare1 }) == ResultStatus::ok);
	EXPECT(timer.EnableDMARequest({ TIMAdapterG4::DMARequest::CaptureCompare1, TIMAdapterG4::DMARequest::Update }) == ResultStatus::ok);
	timer.SetChannelsState({ { TIMAdapterG4::Channel::C1, TIMAdapterG4::ChannelEnableSelect::EnablePositive } });
	EXPECT((simTim1.CR1 & TIM_CR1_CEN) != 0U);
	EXPECT(simTim1.DIER != 0U);
	EXPECT((simTim1.CCER & TIM_CCER_CC1E) != 0U);
	simTimDeInitCalls.clear();

	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simTimDeInitCalls.size(), 1);
	if (simTimDeInitCalls.size() == 1) {
		const SimTimDeInitCall &call = simTimDeInitCalls[0];
		EXPECT_EQ(call.counterEnabled, 0);
		EXPECT_EQ(call.requestEnables, 0);
		EXPECT_EQ(call.channelEnables, 0);
	}
	EXPECT_EQ(simTim1.DIER, 0);
	EXPECT_EQ(simTim1.CCER, 0);
	EXPECT_EQ(simTim1.CR1, 0);
}


// A channel configuration that was set before the reset is cleared: after SetParameters() the channel reads its default again.
void TestDeinitializationClearsChannelConfiguration() {
	ResetSimulation();
	TimStateProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	TIMAdapterG4::OutputCompareParameters outputCompare;
	outputCompare.channel = TIMAdapterG4::Channel::C1;
	outputCompare.compare = 1234;
	EXPECT(timer.ConfigOutputCompareParameters({ outputCompare }) == ResultStatus::ok);
	EXPECT_EQ(timer.GetOutputCompareParameters(TIMAdapterG4::Channel::C1).compare, 1234);

	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
	EXPECT_EQ(timer.GetOutputCompareParameters(TIMAdapterG4::Channel::C1).compare, 0);
}


// The destructor of an initialized timer resets it, and the destructor of a never-initialized one resets nothing.
void TestDestructorResetsInitializedTimerOnly() {
	ResetSimulation();
	{
		TIMAdapterG4 timer(TIM1, busClockHz);
		EXPECT(timer.SetParameters(ConfiguredParameters(99)) == ResultStatus::ok);
		simTimDeInitCalls.clear();
	}
	EXPECT_EQ(simTimDeInitCalls.size(), 1);
	EXPECT(simTimDeInitCalls.size() == 1 && simTimDeInitCalls[0].instance == TIM1);
	EXPECT_EQ(simTim1.PSC, 0);

	simTimDeInitCalls.clear();
	simTim8.PSC = 5;
	{
		TIMAdapterG4 neverInitialized(TIM8, busClockHz);
	}
	EXPECT(simTimDeInitCalls.empty());
	EXPECT_EQ(simTim8.PSC, 5);
}


}


int main() {
	TestDeinitializationResetsOnlyOwnInstance();
	TestRefusedResetReturnsErrorAndKeepsState();
	TestRefusalsReturnNoInitUntilSetParameters();
	TestHookOrderAndFailingHooks();
	TestInFlightWorkIsStoppedBeforeReset();
	TestDeinitializationClearsChannelConfiguration();
	TestDestructorResetsInitializedTimerOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTimAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestTimAdapterG4: all checks passed\n");
	return 0;
}
