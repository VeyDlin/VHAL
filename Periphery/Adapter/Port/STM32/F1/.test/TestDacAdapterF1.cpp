#include <VHAL.h>
#include <Stm32F1DacSim.h>
#include <Stm32F1DmaSim.h>
#include <Adapter/Port/STM32/F1/DACAdapterF1.h>
#include <cstdio>


// Host tests for the F1 DAC adapter (RM0008 section 12, high-density and connectivity-line parts): the trigger codes of TSELx,
// the wave generation that is off, the output buffer, the enable that follows a configuration, and the continuous output by
// DMA2 with its checks and stop. The register model is in shim/Stm32F1DacSim.h and the DMA model in shim/Stm32F1DmaSim.h.
// The model is the connectivity-line part, where TSEL 001 is TIM3 TRGO; the TIM8 name of the high-density part is not defined
// in this build.


namespace {


int failureCount = 0;

DAC_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDacAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDacAdapterF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	SimDacResetModel();
	regs = DAC_TypeDef();
	SimResetDma(DMA1);
	SimResetDma(DMA2);
	simAhbEnabled = LL_AHB1_GRP1_PERIPH_DMA1 | LL_AHB1_GRP1_PERIPH_DMA2;
}


// The address the adapter writes to a DMA register: the low 32 bits of the pointer, as the register takes them.
uint32 AddressOf(const void *address) {
	return static_cast<uint32>(reinterpret_cast<uintptr_t>(address));
}


// A circular DMA with the given request, direction and width. The request is the one the DAC channel is wired to.
void ConfigureDma(ADMA &dma, ADMA::DMAPeripheralOption request, ADMA::Direction direction, ADMA::DataWidth width) {
	ADMA::Parameters params;
	params.peripheral = request;
	params.direction = direction;
	params.addressMode = ADMA::AddressMode::IncrementingToFixed;
	params.circularMode = true;
	params.dataWidth = width;

	EXPECT(dma.SetParameters(params) == ResultStatus::ok);
}


void ConfigureDacDma(ADMA &dma, ADMA::DMAPeripheralOption request) {
	ConfigureDma(dma, request, ADMA::Direction::MemoryToPeripheral, ADMA::DataWidth::B16);
}


// WriteContinuous() needs a hardware trigger. Each continuous case selects Timer 3 first, so the result depends on the DMA.
void SetTimer3Trigger(DACAdapterF1 &adapter) {
	DACAdapterF1::Parameters params;
	params.triggerSource = DACAdapterF1::TriggerSource::Timer3Trigger;

	adapter.SetParameters(params);
}


// The TSELx code of channel 1 in CR, the bits 3 to 5.
uint32 Tsel1(uint32 cr) {
	return cr & DAC_CR_TSEL1;
}


// Configures a fresh channel with one trigger and reads the TSEL1 code that reached CR.
void ExpectTsel(DACAdapterF1::TriggerSourceOption source, uint32 code, int line) {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1::Parameters params;
	params.triggerSource = source;

	adapter.SetParameters(params);

	ExpectEqual(Tsel1(regs.CR), code, "Tsel1(regs.CR) == code", line);
}


void TestDefaultTriggerIsSoftware() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1::Parameters params;

	adapter.SetParameters(params);

	EXPECT_EQ(simDacInitCount, 1);
	EXPECT_EQ(simDacLastTrigger, LL_DAC_TRIG_SOFTWARE);
	EXPECT_EQ(Tsel1(regs.CR), LL_DAC_TRIG_SOFTWARE);
}



// Timer 6 is the zero code of TSEL, so a channel that names it must still get it, not software.
void TestNamedTimer6TriggerIsNotSoftware() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1::Parameters params;
	params.triggerSource = DACAdapterF1::TriggerSource::Timer6Trigger;

	adapter.SetParameters(params);

	EXPECT_EQ(Tsel1(regs.CR), 0);
	EXPECT(Tsel1(regs.CR) != LL_DAC_TRIG_SOFTWARE);
}



// Each named source writes its TSEL1 code of RM0008 Table 74: 000 TIM6, 001 TIM3 (TIM8 on high density), 010 TIM7, 011 TIM5,
// 100 TIM2, 101 TIM4, 110 EXTI line 9 and 111 software.
void TestTriggerCodesMatchTable74() {
	ExpectTsel(DACAdapterF1::TriggerSource::Timer6Trigger, 0x00, __LINE__);
	ExpectTsel(DACAdapterF1::TriggerSource::Timer7Trigger, 0x10, __LINE__);
	ExpectTsel(DACAdapterF1::TriggerSource::Timer5Trigger, 0x18, __LINE__);
	ExpectTsel(DACAdapterF1::TriggerSource::Timer2Trigger, 0x20, __LINE__);
	ExpectTsel(DACAdapterF1::TriggerSource::Timer4Trigger, 0x28, __LINE__);
	ExpectTsel(DACAdapterF1::TriggerSource::InterruptLine9, 0x30, __LINE__);
	ExpectTsel(DACAdapterF1::TriggerSource::Timer3Trigger, 0x08, __LINE__);
	ExpectTsel(DACAdapterF1::TriggerSource::Software, 0x38, __LINE__);
}



// The F1 has no wave generation in the contract, so the adapter writes WAVE1 as off on every configuration, even when the
// register held a noise or triangle wave before. RM0008 12.3.6 says TSEL may not change while the channel is enabled, so the
// first configuration is the one that counts here.
void TestWaveGenerationIsOff() {
	ResetCase();
	regs.CR = 0x40;
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1::Parameters params;

	adapter.SetParameters(params);

	EXPECT_EQ(regs.CR & DAC_CR_WAVE1, 0);
}



// The output buffer is on by default (BOFF1 clear) and off when the contract says so.
void TestOutputBufferBit() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1::Parameters params;
	adapter.SetParameters(params);
	EXPECT_EQ(regs.CR & DAC_CR_BOFF1, 0);

	ResetCase();
	DACAdapterF1 disabled(&regs, 1);
	params.outputBuffer = DACAdapterF1::OutputBuffer::Disable;
	disabled.SetParameters(params);
	EXPECT(regs.CR & DAC_CR_BOFF1);
}



// Sample-and-hold and the internal output connection do not exist on the F1, so the configuration is refused and nothing is
// written or enabled.
void TestSampleHoldIsRefused() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1::Parameters params;
	params.outputMode = DACAdapterF1::OutputMode::SampleHold;

	adapter.SetParameters(params);

	EXPECT_EQ(simDacInitCount, 0);
	EXPECT_EQ(simDacEnableCount, 0);
	EXPECT_EQ(regs.CR & DAC_CR_EN1, 0);
}



void TestInternalConnectionIsRefused() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1::Parameters params;
	params.outputConnection = DACAdapterF1::OutputConnection::Internal;

	adapter.SetParameters(params);

	EXPECT_EQ(simDacInitCount, 0);
	EXPECT_EQ(regs.CR & DAC_CR_EN1, 0);
}



// The channel is enabled only after the initialization succeeded. A refused configuration leaves it off.
void TestEnableSkippedAfterFailedInitialization() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	adapter.beforePeripheryInitialization = []() {
		return ResultStatus::error;
	};
	DACAdapterF1::Parameters params;

	adapter.SetParameters(params);

	EXPECT_EQ(simDacInitCount, 0);
	EXPECT_EQ(simDacEnableCount, 0);
}



// The data is written to the 12-bit right-aligned holding register of the channel.
void TestWriteReachesHoldingRegister() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 2);

	EXPECT(adapter.Write(0xABC) == ResultStatus::ok);
	EXPECT_EQ(simDacLastData, 0xABC);
}



// The F1 DAC has no interrupt and no underrun flag, so the handler reports nothing.
void TestIrqHandlerReportsNothing() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	int errors = 0;
	adapter.onError = [&errors](DACAdapterF1::Error) {
		errors++;
	};

	adapter.IrqHandler();

	EXPECT_EQ(errors, 0);
}



// No DMA attached: the continuous output and its stop have nothing to drive.
void TestContinuousWithoutDmaIsNotAvailable() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	uint16 samples[4] = { 1, 2, 3, 4 };

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::notAvailable);
	EXPECT(adapter.StopDMA() == ResultStatus::notAvailable);
}



// Channel 1 runs on DMA2 channel 3 with the DAC_Channel1 request. The count is in 16-bit samples and is not doubled.
void TestContinuousStartsDmaOnChannel1() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel1);
	adapter.SetDMA(&dma);
	uint16 samples[4] = { 0x100, 0x200, 0x300, 0x400 };

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::ok);

	const DMA_Channel_TypeDef &channel = SimChannel(DMA2, 3);
	EXPECT(LL_DMA_IsEnabledChannel(DMA2, 3) != 0);
	EXPECT_EQ(channel.CNDTR, 4);
	EXPECT_EQ(channel.CPAR, 0x40007408U);
	EXPECT_EQ(channel.CMAR, AddressOf(samples));
	EXPECT((channel.CCR & DMA_CCR_DIR) != 0);
	EXPECT((channel.CCR & DMA_CCR_CIRC) != 0);
	EXPECT((channel.CCR & DMA_CCR_PSIZE) == DMA_CCR_PSIZE_0);
	EXPECT((channel.CCR & DMA_CCR_MSIZE) == DMA_CCR_MSIZE_0);

	EXPECT((regs.CR & DAC_CR_DMAEN1) != 0);
	EXPECT((regs.CR & DAC_CR_TEN1) != 0);
	EXPECT((regs.CR & DAC_CR_DMAEN2) == 0);
}



// Channel 2 runs on DMA2 channel 4 with the DAC_Channel2 request, and its own DAC bits.
void TestContinuousStartsDmaOnChannel2() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 2);
	SetTimer3Trigger(adapter);
	ADMA dma(DMA2, 4);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel2);
	adapter.SetDMA(&dma);
	uint16 samples[2] = { 0x010, 0x020 };

	EXPECT(adapter.WriteContinuous(samples, 2) == ResultStatus::ok);

	EXPECT(LL_DMA_IsEnabledChannel(DMA2, 4) != 0);
	EXPECT_EQ(SimChannel(DMA2, 4).CNDTR, 2);
	EXPECT_EQ(SimChannel(DMA2, 4).CPAR, 0x40007414U);

	EXPECT((regs.CR & DAC_CR_DMAEN2) != 0);
	EXPECT((regs.CR & DAC_CR_TEN2) != 0);
	EXPECT((regs.CR & DAC_CR_DMAEN1) == 0);
}



// Channel 1 on DMA1, or on another channel of DMA2, is refused: the request is wired to DMA2 channel 3 only.
void TestContinuousRefusesWrongChannel() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };

	ADMA otherChannel(DMA2, 4);
	ConfigureDacDma(otherChannel, ADMA::Peripheral::DacChannel2);
	adapter.SetDMA(&otherChannel);
	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);

	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 4));
	EXPECT((regs.CR & DAC_CR_DMAEN1) == 0);
}



// Channel 2 on DMA2 channel 3 is refused: channel 2 is wired to channel 4.
void TestContinuousRefusesChannel2OnChannel3() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 2);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel1);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
	EXPECT((regs.CR & DAC_CR_DMAEN2) == 0);
}



// The TIM6_UP request shares DMA2 channel 3 with the DAC, but it is not the DAC request, so it is refused.
void TestContinuousRefusesWrongRequest() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::Tim6Up);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
}



void TestContinuousRefusesByteWidth() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ConfigureDma(dma, ADMA::Peripheral::DacChannel1, ADMA::Direction::MemoryToPeripheral, ADMA::DataWidth::B8);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
}



void TestContinuousRefusesWrongDirection() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ConfigureDma(dma, ADMA::Peripheral::DacChannel1, ADMA::Direction::PeripheralToMemory, ADMA::DataWidth::B16);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
}



// A count of zero, or a count that is not a whole number of items, is refused by the DMA and nothing is started.
void TestContinuousRefusesBadCount() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel1);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 0) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
	EXPECT((regs.CR & DAC_CR_DMAEN1) == 0);
}



// The software trigger writes one request per SWTRIG write, so it cannot clock a continuous output.
void TestContinuousRefusesSoftwareTrigger() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel1);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
}



// The holding register is fixed, so a DMA that increments its peripheral side is refused.
void TestContinuousRefusesPeripheralIncrement() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ADMA::Parameters params;
	params.peripheral = ADMA::Peripheral::DacChannel1;
	params.direction = ADMA::Direction::MemoryToPeripheral;
	params.addressMode = ADMA::AddressMode::IncrementingToIncrementing;
	params.circularMode = true;
	params.dataWidth = ADMA::DataWidth::B16;
	dma.SetParameters(params);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
}



// A continuous output repeats the buffer, so a normal (non-circular) DMA is refused.
void TestContinuousRefusesNormalDma() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	uint16 samples[4] = { 1, 2, 3, 4 };
	ADMA dma(DMA2, 3);
	ADMA::Parameters params;
	params.peripheral = ADMA::Peripheral::DacChannel1;
	params.direction = ADMA::Direction::MemoryToPeripheral;
	params.addressMode = ADMA::AddressMode::IncrementingToFixed;
	params.circularMode = false;
	params.dataWidth = ADMA::DataWidth::B16;
	dma.SetParameters(params);
	adapter.SetDMA(&dma);

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::invalidParameter);
	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
}



// A second start while the channel runs is refused as busy, and the first run is left as it is.
void TestContinuousWhileRunningIsBusy() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel1);
	adapter.SetDMA(&dma);
	uint16 samples[4] = { 1, 2, 3, 4 };

	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::ok);
	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::busy);
	EXPECT_EQ(SimChannel(DMA2, 3).CNDTR, 4);
}



// StopDMA() stops the DMA channel and clears the request and the trigger of the DAC channel.
void TestStopDmaStopsChannelAndRequest() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel1);
	adapter.SetDMA(&dma);
	uint16 samples[4] = { 1, 2, 3, 4 };
	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::ok);

	EXPECT(adapter.StopDMA() == ResultStatus::ok);

	EXPECT(!LL_DMA_IsEnabledChannel(DMA2, 3));
	EXPECT((regs.CR & DAC_CR_DMAEN1) == 0);
	EXPECT((regs.CR & DAC_CR_TEN1) == 0);
}


// Deinitialization ends the continuous output of its channel, and turns that channel off, with its trigger and DMA request. The
// other channel of the same DAC keeps its enable.
void TestDeinitializationTurnsOnlyItsChannelOff() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	DACAdapterF1 neighbour(&regs, 2);
	SetTimer3Trigger(adapter);
	SetTimer3Trigger(neighbour);
	ADMA dma(DMA2, 3);
	ConfigureDacDma(dma, ADMA::Peripheral::DacChannel1);
	adapter.SetDMA(&dma);
	uint16 samples[4] = { 1, 2, 3, 4 };
	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::ok);
	EXPECT((regs.CR & DAC_CR_EN1) != 0);
	EXPECT((regs.CR & DAC_CR_EN2) != 0);

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	// The DMA belongs to its own adapter, so the DAC leaves its channel running.
	EXPECT(LL_DMA_IsEnabledChannel(DMA2, 3) != 0);
	EXPECT((regs.CR & DAC_CR_EN1) == 0);
	EXPECT((regs.CR & DAC_CR_DMAEN1) == 0);
	EXPECT((regs.CR & DAC_CR_TEN1) == 0);
	EXPECT((regs.CR & DAC_CR_EN2) != 0);
}


// A deinitialized channel refuses its checked operations, with no write, until SetParameters() configures it again.
void TestDeinitializedChannelRefusesOperationsUntilSetParameters() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	uint32 crBefore = regs.CR;
	uint16 samples[4] = { 1, 2, 3, 4 };
	EXPECT(adapter.Write(0x123) == ResultStatus::noInit);
	EXPECT(adapter.Enable() == ResultStatus::noInit);
	EXPECT(adapter.Disable() == ResultStatus::noInit);
	EXPECT(adapter.WriteContinuous(samples, 4) == ResultStatus::noInit);
	EXPECT(adapter.StopDMA() == ResultStatus::noInit);
	EXPECT(regs.CR == crBefore);
	EXPECT(simDacLastData == 0);

	SetTimer3Trigger(adapter);
	EXPECT(adapter.Write(0x123) == ResultStatus::ok);
	EXPECT(simDacLastData == 0x123);
	EXPECT((regs.CR & DAC_CR_EN1) != 0);
}


// The hooks run in order: before, the port's part, then the after-hook, which sees the channel already deinitialized. A failing
// before-hook changes nothing.
void TestHooksRunInOrderAndAFailingBeforeHookChangesNothing() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);

	adapter.beforePeripheryDeinitialization = []() { return ResultStatus::busy; };
	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT((regs.CR & DAC_CR_EN1) != 0);

	uint32 trace = 0;
	adapter.beforePeripheryDeinitialization = [&trace]() {
		trace = (regs.CR & DAC_CR_EN1) != 0 ? 1 : 9;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&trace, &adapter]() {
		trace = (adapter.Write(0) == ResultStatus::noInit && (regs.CR & DAC_CR_EN1) == 0) ? 2 : 8;
		return ResultStatus::ok;
	};
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(trace, 2);
}


// A failing after-hook is reported, but the channel is already off and the adapter is deinitialized.
void TestFailingAfterHookIsReportedAfterTheReset() {
	ResetCase();
	DACAdapterF1 adapter(&regs, 1);
	SetTimer3Trigger(adapter);
	adapter.afterPeripheryDeinitialization = []() { return ResultStatus::error; };

	EXPECT(adapter.Deinitialization() == ResultStatus::error);
	EXPECT((regs.CR & DAC_CR_EN1) == 0);
	EXPECT(adapter.Write(1) == ResultStatus::noInit);
}


// A never-initialized channel writes nothing when it is destroyed. An initialized one is turned off by its destructor, and a
// deinitialized one is not turned off again.
void TestDestructorDeinitializesOnlyAnInitializedChannel() {
	ResetCase();

	{
		DACAdapterF1 idle(&regs, 1);
	}
	EXPECT(regs.CR == 0);

	{
		DACAdapterF1 adapter(&regs, 1);
		SetTimer3Trigger(adapter);
	}
	EXPECT((regs.CR & DAC_CR_EN1) == 0);

	{
		DACAdapterF1 adapter(&regs, 1);
		SetTimer3Trigger(adapter);
		EXPECT(adapter.Deinitialization() == ResultStatus::ok);
		regs.CR |= DAC_CR_EN1;
	}
	EXPECT((regs.CR & DAC_CR_EN1) != 0);
}


}


int main() {
	TestDefaultTriggerIsSoftware();
	TestNamedTimer6TriggerIsNotSoftware();
	TestTriggerCodesMatchTable74();
	TestWaveGenerationIsOff();
	TestOutputBufferBit();
	TestSampleHoldIsRefused();
	TestInternalConnectionIsRefused();
	TestEnableSkippedAfterFailedInitialization();
	TestWriteReachesHoldingRegister();
	TestIrqHandlerReportsNothing();
	TestContinuousWithoutDmaIsNotAvailable();
	TestContinuousStartsDmaOnChannel1();
	TestContinuousStartsDmaOnChannel2();
	TestContinuousRefusesWrongChannel();
	TestContinuousRefusesChannel2OnChannel3();
	TestContinuousRefusesWrongRequest();
	TestContinuousRefusesByteWidth();
	TestContinuousRefusesWrongDirection();
	TestContinuousRefusesBadCount();
	TestContinuousRefusesSoftwareTrigger();
	TestContinuousRefusesPeripheralIncrement();
	TestContinuousRefusesNormalDma();
	TestContinuousWhileRunningIsBusy();
	TestStopDmaStopsChannelAndRequest();
	TestDeinitializationTurnsOnlyItsChannelOff();
	TestDeinitializedChannelRefusesOperationsUntilSetParameters();
	TestHooksRunInOrderAndAFailingBeforeHookChangesNothing();
	TestFailingAfterHookIsReportedAfterTheReset();
	TestDestructorDeinitializesOnlyAnInitializedChannel();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDacAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDacAdapterF1: all checks passed\n");
	return 0;
}
