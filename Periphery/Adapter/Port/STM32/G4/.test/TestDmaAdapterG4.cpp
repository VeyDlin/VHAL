#include <VHAL.h>
#include <Stm32G4DmaSim.h>
#include <Adapter/Port/STM32/G4/DMAAdapterG4.h>
#include <cstdio>


// Host tests of the G4 DMA adapter's Deinitialization(): the channel is ended and reset alone, its DMAMUX request is set back to
// MEM2MEM, the neighbour channels and the other DMA instance are untouched, the hooks run in order, the refusals return noInit,
// and the destructor turns off an initialized channel only.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDmaAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDmaAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The state is readable by a derived class only: the tests read it through this probe.
class DmaStateProbe: public DMAAdapterG4 {
public:
	DmaStateProbe(DMA_TypeDef *dma, uint32 channel): DMAAdapterG4(dma, channel) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// Resets the controllers, the DMAMUX and the call record before each test.
void ResetSimulation() {
	simDma1 = DMA_TypeDef{};
	simDma2 = DMA_TypeDef{};
	for (DMAMUX_Channel_TypeDef &request : simDmamux) {
		request = DMAMUX_Channel_TypeDef{};
	}
	simDeInitCalls.clear();
	simDeInitResult = static_cast<uint32>(SUCCESS);
}


DMAAdapterG4::Parameters ValidParameters() {
	DMAAdapterG4::Parameters parameters;
	parameters.peripheral = DMAAdapterG4::Peripheral::Usart1Rx;
	parameters.direction = DMAAdapterG4::Direction::PeripheralToMemory;
	parameters.addressMode = DMAAdapterG4::AddressMode::FixedToIncrementing;
	parameters.dataWidth = DMAAdapterG4::DataWidth::B8;
	return parameters;
}


// A normal-mode run of four bytes on channel 3 of DMA1 (channel index 2).
void StartRun(DmaStateProbe &dma) {
	static uint8 source[4] = { 1, 2, 3, 4 };
	static uint8 target[4] = {};
	EXPECT(dma.SetParameters(ValidParameters()) == ResultStatus::ok);
	EXPECT(dma.Start(source, target, 4) == ResultStatus::ok);
}


// The channel of the test runs, and its neighbour channel 2 runs with its own request and interrupt flag.
void TestDeinitializationEndsOwnChannelAndNoOther() {
	ResetSimulation();
	DmaStateProbe dma(DMA1, 3);
	StartRun(dma);
	EXPECT(simDma1.channels[2].CCR & DMA_CCR_EN);

	simDma1.channels[1].CCR |= DMA_CCR_EN | DMA_CCR_TCIE;
	simDma1.channels[1].CNDTR = 7;
	LL_DMA_SetPeriphRequest(DMA1, 1, LL_DMAMUX_REQ_USART2_RX);
	simDma1.ISR = SimFlag(1, 1) | SimFlag(2, 1);
	simDma2.channels[0].CCR = DMA_CCR_EN;
	uint32 neighbourCcr = simDma1.channels[1].CCR;
	uint32 neighbourCndtr = simDma1.channels[1].CNDTR;
	uint32 neighbourRequest = simDmamux[1].CCR;
	uint32 otherInstanceCcr = simDma2.channels[0].CCR;

	EXPECT(dma.Deinitialization() == ResultStatus::ok);

	EXPECT_EQ(simDma1.channels[2].CCR, 0);
	EXPECT_EQ(simDma1.channels[2].CNDTR, 0);
	EXPECT_EQ(simDma1.channels[2].CPAR, 0);
	EXPECT_EQ(simDma1.channels[2].CMAR, 0);
	EXPECT_EQ(simDmamux[2].CCR & DMAMUX_CxCR_DMAREQ_ID, LL_DMAMUX_REQ_MEM2MEM);
	EXPECT(simDma1.ISR & SimFlag(1, 1));
	EXPECT(!(simDma1.ISR & SimFlag(2, 1)));

	EXPECT_EQ(simDma1.channels[1].CCR, neighbourCcr);
	EXPECT_EQ(simDma1.channels[1].CNDTR, neighbourCndtr);
	EXPECT_EQ(simDmamux[1].CCR, neighbourRequest);
	EXPECT_EQ(simDma2.channels[0].CCR, otherInstanceCcr);

	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0].instance == 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0].channel == 2);
	EXPECT(dma.State() == IAdapter::PeripheryState::deinitialized);
}


// After Deinitialization() the operations that return a status refuse with noInit; SetParameters() brings the channel back.
void TestOperationsRefuseThenWorkAfterSetParameters() {
	ResetSimulation();
	DmaStateProbe dma(DMA1, 3);
	StartRun(dma);
	EXPECT(dma.Deinitialization() == ResultStatus::ok);

	static uint8 source[4] = { 1, 2, 3, 4 };
	static uint8 target[4] = {};
	EXPECT(dma.Stop() == ResultStatus::noInit);
	EXPECT(dma.GetStatus() == ResultStatus::noInit);
	EXPECT(dma.Start(source, target, 4) == ResultStatus::noInit);
	EXPECT(!(simDma1.channels[2].CCR & DMA_CCR_EN));

	EXPECT(dma.SetParameters(ValidParameters()) == ResultStatus::ok);
	EXPECT(dma.State() == IAdapter::PeripheryState::initialized);
	EXPECT(dma.Start(source, target, 4) == ResultStatus::ok);
	EXPECT(simDma1.channels[2].CCR & DMA_CCR_EN);
}


// A failing before-hook stops the call with its status, and nothing is changed.
void TestFailingBeforeHookChangesNothing() {
	ResetSimulation();
	DmaStateProbe dma(DMA1, 3);
	StartRun(dma);
	int afterCount = 0;
	dma.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::busy; };
	dma.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(dma.Deinitialization() == ResultStatus::busy);
	EXPECT(simDma1.channels[2].CCR & DMA_CCR_EN);
	EXPECT(simDeInitCalls.empty());
	EXPECT_EQ(afterCount, 0);
	EXPECT(dma.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs first, the LL reset second, and the after-hook last, when the state is already deinitialized. A failing
// after-hook returns its status, and the state stays deinitialized: the channel is already off.
void TestHookOrderAndFailingAfterHookKeepsState() {
	ResetSimulation();
	DmaStateProbe dma(DMA1, 3);
	StartRun(dma);
	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		int hookSteps = 0;
		size_t resetCallsBeforeAfterHook = 0;
		IAdapter::PeripheryState stateInAfterHook = IAdapter::PeripheryState::notInitialized;
	};
	HookTrail trail;
	int& hookSteps = trail.hookSteps;
	size_t& resetCallsBeforeAfterHook = trail.resetCallsBeforeAfterHook;
	IAdapter::PeripheryState& stateInAfterHook = trail.stateInAfterHook;
	dma.beforePeripheryDeinitialization = [&trail] () -> ResultStatus {
		EXPECT_EQ(trail.hookSteps, 0);
		trail.hookSteps = 1;
		return ResultStatus::ok;
	};
	dma.afterPeripheryDeinitialization = [&trail, &dma] () -> ResultStatus {
		EXPECT_EQ(trail.hookSteps, 1);
		trail.hookSteps = 2;
		trail.resetCallsBeforeAfterHook = simDeInitCalls.size();
		trail.stateInAfterHook = dma.State();
		return ResultStatus::error;
	};

	EXPECT(dma.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(hookSteps, 2);
	EXPECT_EQ(resetCallsBeforeAfterHook, 1);
	EXPECT(stateInAfterHook == IAdapter::PeripheryState::deinitialized);
	EXPECT(dma.State() == IAdapter::PeripheryState::deinitialized);
}


// When LL_DMA_DeInit() returns ERROR, the call returns error, the state stays initialized and the after-hook does not run.
void TestLlErrorKeepsStateAndSkipsAfterHook() {
	ResetSimulation();
	DmaStateProbe dma(DMA1, 3);
	StartRun(dma);
	int afterCount = 0;
	dma.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	simDeInitResult = static_cast<uint32>(ERROR);

	EXPECT(dma.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(dma.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	simDeInitResult = static_cast<uint32>(SUCCESS);
}


// The destructor of an initialized adapter turns its channel off, and the destructor of a never-initialized one calls nothing.
void TestDestructorTurnsOffOnlyInitializedChannel() {
	ResetSimulation();
	{
		DMAAdapterG4 dma(DMA1, 3);
		dma.SetParameters(ValidParameters());
		static uint8 source[4] = { 1, 2, 3, 4 };
		static uint8 target[4] = {};
		dma.Start(source, target, 4);
		EXPECT(simDma1.channels[2].CCR & DMA_CCR_EN);
	}
	EXPECT(!(simDma1.channels[2].CCR & DMA_CCR_EN));
	EXPECT_EQ(simDeInitCalls.size(), 1);

	{
		DMAAdapterG4 never(DMA2, 1);
	}
	EXPECT_EQ(simDeInitCalls.size(), 1);
}


}


int main() {
	TestDeinitializationEndsOwnChannelAndNoOther();
	TestOperationsRefuseThenWorkAfterSetParameters();
	TestFailingBeforeHookChangesNothing();
	TestHookOrderAndFailingAfterHookKeepsState();
	TestLlErrorKeepsStateAndSkipsAfterHook();
	TestDestructorTurnsOffOnlyInitializedChannel();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDmaAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDmaAdapterG4: all checks passed\n");
	return 0;
}
