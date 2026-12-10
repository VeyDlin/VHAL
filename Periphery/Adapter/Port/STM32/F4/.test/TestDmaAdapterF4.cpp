#include <VHAL.h>
#include <Stm32F4DmaSim.h>
#include <Adapter/Port/STM32/F4/DMAAdapterF4.h>
#include <cstdio>


// Host tests for the F4 DMA adapter: the run mode a started transfer latches, and what the transfer-complete interrupt does
// in a normal run and in a circular run. The register model is in shim/Stm32F4DmaSim.h.


namespace {


int failureCount = 0;
int completions = 0;
uint16 source[4] = { 1, 2, 3, 4 };
uint16 peripheralRegister = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDmaAdapterF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDmaAdapterF4.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


// Stream 5 of DMA1 is the stream the DAC channel 1 is wired to. Its transfer-complete flag is bit 5 of the HISR group
// that starts at bit 6, so the flag is bit 11 of HISR.
constexpr uint32 Stream5TransferCompleteFlag = 1U << 11;


void ResetCase() {
	simDma1 = DMA_TypeDef();
	simDma2 = DMA_TypeDef();
	completions = 0;
}


// A 16-bit memory-to-peripheral transfer on DMA1 stream 5, request channel 7, in the given run mode.
void ConfigureDma(ADMA &dma, bool circular) {
	ADMA::Parameters params;
	params.peripheral = ADMA::Peripheral::Channel7;
	params.direction = ADMA::Direction::MemoryToPeripheral;
	params.addressMode = ADMA::AddressMode::IncrementingToFixed;
	params.circularMode = circular;
	params.dataWidth = ADMA::DataWidth::B16;

	EXPECT(dma.SetParameters(params) == ResultStatus::ok);
}


void TestCircularStartLatchesCircularRun() {
	ResetCase();

	ADMA dma(DMA1, 5);
	ConfigureDma(dma, true);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);

	EXPECT(dma.IsRunCircular());
}


void TestNormalStartLatchesNormalRun() {
	ResetCase();

	ADMA dma(DMA1, 5);
	ConfigureDma(dma, false);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);

	EXPECT(!dma.IsRunCircular());
}


// The run mode is the one of the last started transfer, so a normal run after a circular one reports normal.
void TestRunModeFollowsLastStart() {
	ResetCase();

	ADMA dma(DMA1, 5);
	ConfigureDma(dma, true);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);
	EXPECT(dma.IsRunCircular());

	EXPECT(dma.Stop() == ResultStatus::ok);
	ConfigureDma(dma, false);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);
	EXPECT(!dma.IsRunCircular());
}


// A normal run ends at its transfer-complete interrupt: the callback runs once, the interrupt is switched off and the status is ok.
void TestNormalCompletionEndsRun() {
	ResetCase();

	ADMA dma(DMA1, 5);
	ConfigureDma(dma, false);
	dma.SetOnTransferComplete([]() {
		completions++;
	});
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);

	simDma1.HISR = Stream5TransferCompleteFlag;
	dma.IrqHandler();

	EXPECT_EQ(completions, 1);
	EXPECT(!LL_DMA_IsEnabledIT_TC(DMA1, 5));
	EXPECT(dma.GetStatus() == ResultStatus::ok);

	simDma1.HISR = Stream5TransferCompleteFlag;
	dma.IrqHandler();
	EXPECT_EQ(completions, 1);
}


// GetStatus must read the stream's enable bit before its transfer-complete flag. A normal transfer sets TCIF and clears EN at its end,
// so a run that ends during the status read reports ok when the enable bit is read first: the flag is set by the time it is read. The
// model ends the run at the enable read. Code that reads the flag first sees the run still going, then the enable bit as cleared, and
// reports stop.
void TestRunEndingBetweenStatusReadsReportsOk() {
	ResetCase();

	ADMA dma(DMA1, 5);
	ConfigureDma(dma, false);
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);

	simDmaEndBeforeEnableRead = true;
	EXPECT(dma.GetStatus() == ResultStatus::ok);
	EXPECT(!SimDmaStreamEnabled(DMA1, 5));
	simDmaEndBeforeEnableRead = false;
}


// A circular run never ends at its transfer-complete interrupt: every completion calls back, the interrupt stays on and the stream keeps running.
void TestCircularCompletionKeepsRunning() {
	ResetCase();

	ADMA dma(DMA1, 5);
	ConfigureDma(dma, true);
	dma.SetOnTransferComplete([]() {
		completions++;
	});
	EXPECT(dma.Start(source, &peripheralRegister, 4) == ResultStatus::ok);

	simDma1.HISR = Stream5TransferCompleteFlag;
	dma.IrqHandler();
	simDma1.HISR = Stream5TransferCompleteFlag;
	dma.IrqHandler();

	EXPECT_EQ(completions, 2);
	EXPECT(LL_DMA_IsEnabledIT_TC(DMA1, 5));
	EXPECT(SimDmaStreamEnabled(DMA1, 5));
	EXPECT(dma.GetStatus() == ResultStatus::ok);
}


} // namespace


int main() {
	TestCircularStartLatchesCircularRun();
	TestNormalStartLatchesNormalRun();
	TestRunModeFollowsLastStart();
	TestNormalCompletionEndsRun();
	TestRunEndingBetweenStatusReadsReportsOk();
	TestCircularCompletionKeepsRunning();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all F4 DMA checks passed\n");
	return 0;
}
