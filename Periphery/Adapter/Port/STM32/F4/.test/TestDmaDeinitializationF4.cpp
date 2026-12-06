#include <VHAL.h>
#include <Stm32F4DmaSim.h>
#include <Adapter/Port/STM32/F4/DMAAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 DMA Deinitialization(). The register model and the LL_DMA_DeInit record are in shim/Stm32F4DmaSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDmaDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


uint16 source[4] = { 1, 2, 3, 4 };
uint16 peripheralRegister = 0;


void ResetCase() {
	simDma1 = DMA_TypeDef{};
	simDma2 = DMA_TypeDef{};
	simDmaDeInitCalls.clear();
	simDmaDeInitFails = false;
}


// A 16-bit memory-to-peripheral transfer on DMA1 stream 5, request channel 7.
ADMA::Parameters StreamParameters() {
	ADMA::Parameters params;
	params.peripheral = ADMA::Peripheral::Channel7;
	params.direction = ADMA::Direction::MemoryToPeripheral;
	params.addressMode = ADMA::AddressMode::IncrementingToFixed;
	params.dataWidth = ADMA::DataWidth::B16;
	return params;
}


// The call resets the adapter's own stream, and only that one: the stream next to it and the same stream of the other controller keep their values.
void TestDeinitializationResetsOwnStreamOnly() {
	ResetCase();
	ADMA dma(DMA1, 5);

	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);
	simDma1.CR[4] = 0x1234;
	simDma2.CR[5] = 0x5678;
	EXPECT(simDma1.CR[5] != 0);

	EXPECT(dma.Deinitialization() == ResultStatus::ok);
	EXPECT(simDmaDeInitCalls.size() == 1);
	EXPECT(simDmaDeInitCalls.size() == 1 && simDmaDeInitCalls[0].dma == &simDma1 && simDmaDeInitCalls[0].stream == 5);
	EXPECT(simDma1.CR[5] == 0);
	EXPECT(simDma1.CR[4] == 0x1234);
	EXPECT(simDma2.CR[5] == 0x5678);
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the stream back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	ADMA dma(DMA1, 5);

	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);
	EXPECT(dma.Deinitialization() == ResultStatus::ok);

	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::noInit);
	EXPECT(dma.Stop() == ResultStatus::noInit);
	EXPECT(dma.GetStatus() == ResultStatus::noInit);

	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);
}


// A run that is in progress when the call comes is ended: the stream is off, and a new run starts after the next SetParameters().
void TestRunningTransferIsEnded() {
	ResetCase();
	ADMA dma(DMA1, 5);
	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);

	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::busy);

	EXPECT(dma.Deinitialization() == ResultStatus::ok);
	EXPECT((simDma1.CR[5] & DMA_SxCR_EN) == 0);

	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);
}


// The hooks run in order: the before-hook first, with the stream still configured, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	ADMA dma(DMA1, 5);
	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);

	std::vector<int> order;
	std::size_t callsAtBefore = 99;
	std::size_t callsAtAfter = 99;
	dma.beforePeripheryDeinitialization = [&order, &callsAtBefore]() -> ResultStatus {
		order.push_back(1);
		callsAtBefore = simDmaDeInitCalls.size();
		return ResultStatus::ok;
	};
	dma.afterPeripheryDeinitialization = [&order, &callsAtAfter]() -> ResultStatus {
		order.push_back(3);
		callsAtAfter = simDmaDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(dma.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(callsAtBefore == 0);
	EXPECT(callsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the stream keeps its configuration, nothing is reset, and the stream still starts.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	ADMA dma(DMA1, 5);
	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);
	uint32 crBefore = simDma1.CR[5];

	int afterCount = 0;
	dma.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	dma.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(dma.Deinitialization() == ResultStatus::busy);
	EXPECT(simDmaDeInitCalls.empty());
	EXPECT(simDma1.CR[5] == crBefore);
	EXPECT(afterCount == 0);
	EXPECT(dma.GetStatus() != ResultStatus::noInit);
}


// When the LL reset returns ERROR, the call returns error, the after-hook does not run, and the stream stays initialized.
void TestLlErrorLeavesStateAndAfterHookAlone() {
	ResetCase();
	ADMA dma(DMA1, 5);
	EXPECT(dma.SetParameters(StreamParameters()) == ResultStatus::ok);

	int afterCount = 0;
	dma.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	simDmaDeInitFails = true;
	EXPECT(dma.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);
	EXPECT(dma.GetStatus() != ResultStatus::noInit);
}


// A stream that was never given a controller has nothing to reset: the call returns invalidParameter and resets nothing.
void TestNeverConfiguredStreamResetsNothing() {
	ResetCase();
	ADMA dma;
	EXPECT(dma.Deinitialization() == ResultStatus::invalidParameter);
	EXPECT(simDmaDeInitCalls.empty());
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its own stream.
// After an explicit Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetCase();
	{
		ADMA neverInitialized(DMA1, 5);
	}
	EXPECT(simDmaDeInitCalls.empty());

	{
		ADMA initialized(DMA1, 5);
		EXPECT(initialized.SetParameters(StreamParameters()) == ResultStatus::ok);
	}
	EXPECT(simDmaDeInitCalls.size() == 1);
	EXPECT(simDmaDeInitCalls.size() == 1 && simDmaDeInitCalls[0].dma == &simDma1 && simDmaDeInitCalls[0].stream == 5);
	EXPECT(simDma1.CR[5] == 0);

	simDmaDeInitCalls.clear();
	{
		ADMA deinitialized(DMA1, 5);
		EXPECT(deinitialized.SetParameters(StreamParameters()) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simDmaDeInitCalls.clear();
	}
	EXPECT(simDmaDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOwnStreamOnly();
	TestOperationsRefusedUntilSetParameters();
	TestRunningTransferIsEnded();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestLlErrorLeavesStateAndAfterHookAlone();
	TestNeverConfiguredStreamResetsNothing();
	TestDestructorTurnsOwnPeripheryOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDmaDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDmaDeinitializationF4: all checks passed\n");
	return 0;
}
