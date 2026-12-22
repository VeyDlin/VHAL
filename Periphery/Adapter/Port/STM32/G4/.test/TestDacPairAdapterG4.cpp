#include <VHAL.h>
#include <Stm32G4DmaSim.h>
#include <Stm32G4DacSim.h>
#include <Adapter/Port/STM32/G4/DacPairAdapterG4.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>


// Host tests of the G4 DAC pair adapter: the packing of the two 12-bit values, the one write to the dual register, the trigger of
// both channels, the one DMA request of channel 1 with word widths, the stop of the continuous output, the refusal of a DAC with one
// channel, the calls before SetParameters(), a failed initialization that enables nothing, the underrun report, the deinitialization,
// the single writes of the control register that change the enables, the triggers and the DMA request, and the refusal of a pair
// whose outputs are enabled.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDacPairAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDacPairAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


constexpr uint32 bothEnables = DAC_CR_EN1 | DAC_CR_EN2;
constexpr uint32 bothTriggers = DAC_CR_TEN1 | DAC_CR_TEN2;
constexpr uint32 pairControlBits = DAC_CR_EN1 | DAC_CR_EN2 | DAC_CR_TEN1 | DAC_CR_TEN2 | DAC_CR_DMAEN1 | DAC_CR_DMAEN2
	| DAC_CR_DMAUDRIE1 | DAC_CR_DMAUDRIE2;


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class PairStateProbe: public DacPairAdapterG4 {
public:
	PairStateProbe(DAC_TypeDef *dac): DacPairAdapterG4(dac) { }

	PeripheryState State() const {
		return peripheryState;
	}

	Parameters Stored() const {
		return parameters;
	}
};


// Both channels with the defaults of the pair, and a timer trigger, which the pair writes to the trigger field of both channels.
DacPairAdapterG4::Parameters TimerParameters() {
	DacPairAdapterG4::Parameters value;
	value.triggerSource = DacPairAdapterG4::TriggerSource::Timer1Trigger;
	return value;
}


// The DMA of the continuous output: channel 1 of DMA1 with the request of DAC1 channel 1, memory to peripheral, words on both
// sides, the memory address incrementing and the peripheral address fixed.
DmaAdapterG4::Parameters WordDmaParameters(bool circular) {
	DmaAdapterG4::Parameters value;
	value.peripheral = DmaAdapterG4::Peripheral::Dac1Channel1;
	value.direction = DmaAdapterG4::Direction::MemoryToPeripheral;
	value.addressMode = DmaAdapterG4::AddressMode::IncrementingToFixed;
	value.circularMode = circular;
	value.dataWidth = DmaAdapterG4::DataWidth::B32;
	value.periphDataWidth = DmaAdapterG4::DataWidth::B32;
	return value;
}


// The address of the dual holding register as the adapter reads it.
uint32 DualRegisterAddress() {
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(&simDac1.DHR12RD));
}


// Clears the models a test uses, so a test sees only its own writes.
void ResetModels() {
	simDac1 = DAC_TypeDef();
	simDac2 = DAC_TypeDef();
	simDma1 = DMA_TypeDef();
	simDacDeInitCalls.clear();
	simDacControlWrites.clear();
}


// The number of stores to CR that set every bit of mask: the value before the store has none of them and the value after it has all.
std::size_t CountSettingWrites(uint32 mask) {
	std::size_t count = 0;
	for (const DacControlWrite &write : simDacControlWrites) {
		if ((write.before & mask) == 0 && (write.after & mask) == mask) {
			count++;
		}
	}
	return count;
}


// The number of stores to CR that clear every bit of mask: the value before the store has all of them and the value after it has none.
std::size_t CountClearingWrites(uint32 mask) {
	std::size_t count = 0;
	for (const DacControlWrite &write : simDacControlWrites) {
		if ((write.before & mask) == mask && (write.after & mask) == 0) {
			count++;
		}
	}
	return count;
}


struct ContinuousAttempt {
	ResultStatus status = ResultStatus::notAvailable;
	uint32 crBefore = 0;
	uint32 crAfter = 0;
	uint32 counter = 0;
	bool dmaRunning = false;
};


// Sets up the DMA with the parameters given, which the DMA must accept, and the pair on DAC1, then starts a four-word output.
ContinuousAttempt AttemptContinuous(const DmaAdapterG4::Parameters &dmaParameters) {
	ContinuousAttempt attempt;
	ResetModels();

	DmaAdapterG4 dma(DMA1, 1);
	DacPairAdapterG4 pair(DAC1);
	pair.SetDma(&dma);
	if (dma.SetParameters(dmaParameters) != ResultStatus::ok || pair.SetParameters(TimerParameters()) != ResultStatus::ok) {
		return attempt;
	}

	uint32 words[4] = { 1U, 2U, 3U, 4U };
	attempt.crBefore = simDac1.CR;
	attempt.status = pair.WriteContinuous(words, 4);
	attempt.crAfter = simDac1.CR;
	attempt.counter = SimChannel(DMA1, 0).CNDTR;
	attempt.dmaRunning = (SimChannel(DMA1, 0).CCR & DMA_CCR_EN) != 0;
	return attempt;
}


bool IsRefusedWithoutChange(const ContinuousAttempt &attempt) {
	return attempt.status == ResultStatus::invalidParameter
		&& attempt.crAfter == attempt.crBefore
		&& attempt.counter == 0
		&& !attempt.dmaRunning;
}


void TestPack() {
	static_assert(DacPairAdapterG4::Pack(0xABC, 0x123) == 0x01230ABCU, "Pack places the first value in bits 11:0 and the second in 27:16");

	EXPECT_EQ(DacPairAdapterG4::Pack(0xABC, 0x123), 0x01230ABCU);
	EXPECT_EQ(DacPairAdapterG4::Pack(0xFFFF, 0), 0x00000FFFU);
	EXPECT_EQ(DacPairAdapterG4::Pack(0x1ABC, 0x2123), 0x01230ABCU);
}


void TestWriteIsOneWordInTheDualRegister() {
	ResetModels();
	DacPairAdapterG4 pair(DAC1);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	simDac1.DHR12R1 = 0x111U;
	simDac1.DHR12R2 = 0x222U;

	EXPECT(pair.Write(0xABC, 0x123) == ResultStatus::ok);
	EXPECT_EQ(simDac1.DHR12RD, DacPairAdapterG4::Pack(0xABC, 0x123));
	EXPECT_EQ(simDac1.DHR12R1, 0x111U);
	EXPECT_EQ(simDac1.DHR12R2, 0x222U);
}


void TestBothChannelsTakeTheTrigger() {
	ResetModels();
	DacPairAdapterG4 pair(DAC1);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);

	uint32 source = LL_DAC_TRIG_EXT_TIM1_TRGO;
	EXPECT_EQ(simDac1.CR & DAC_CR_TSEL1, source);
	EXPECT_EQ((simDac1.CR & DAC_CR_TSEL2) >> 16, source);
}


void TestWriteContinuousStartsOneDma() {
	ResetModels();
	DmaAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(WordDmaParameters(true)) == ResultStatus::ok);
	DacPairAdapterG4 pair(DAC1);
	pair.SetDma(&dma);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);

	uint32 words[4] = { 0x00100010U, 0x00200020U, 0x00300030U, 0x00400040U };
	EXPECT(pair.WriteContinuous(words, 4) == ResultStatus::ok);

	DMA_Channel_TypeDef &channel = SimChannel(DMA1, 0);
	EXPECT_EQ(channel.CPAR, DualRegisterAddress());
	EXPECT_EQ(channel.CMAR, static_cast<uint32>(reinterpret_cast<std::uintptr_t>(words)));
	EXPECT_EQ(channel.CNDTR, 4U);
	EXPECT((channel.CCR & (DMA_CCR_PSIZE_0 | DMA_CCR_PSIZE_1)) == DMA_CCR_PSIZE_1);
	EXPECT((channel.CCR & (DMA_CCR_MSIZE_0 | DMA_CCR_MSIZE_1)) == DMA_CCR_MSIZE_1);
	EXPECT((channel.CCR & DMA_CCR_EN) != 0);
	EXPECT((simDac1.CR & DAC_CR_DMAEN1) != 0);
	EXPECT((simDac1.CR & DAC_CR_DMAEN2) == 0);
	EXPECT((simDac1.CR & bothTriggers) == bothTriggers);
	EXPECT_EQ(CountSettingWrites(bothTriggers | DAC_CR_DMAEN1), 1U);
}


void TestWriteContinuousRefusesTheDma() {
	DmaAdapterG4::Parameters halfWords = WordDmaParameters(true);
	halfWords.dataWidth = DmaAdapterG4::DataWidth::B16;
	halfWords.periphDataWidth = DmaAdapterG4::DataWidth::B16;
	EXPECT(IsRefusedWithoutChange(AttemptContinuous(halfWords)));

	EXPECT(IsRefusedWithoutChange(AttemptContinuous(WordDmaParameters(false))));

	DmaAdapterG4::Parameters channelTwo = WordDmaParameters(true);
	channelTwo.peripheral = DmaAdapterG4::Peripheral::Dac1Channel2;
	EXPECT(IsRefusedWithoutChange(AttemptContinuous(channelTwo)));
}


void TestStopClearsBothTriggers() {
	ResetModels();
	DmaAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(WordDmaParameters(true)) == ResultStatus::ok);
	DacPairAdapterG4 pair(DAC1);
	pair.SetDma(&dma);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	uint32 words[4] = { 1U, 2U, 3U, 4U };
	EXPECT(pair.WriteContinuous(words, 4) == ResultStatus::ok);
	EXPECT((simDac1.CR & bothTriggers) == bothTriggers);

	simDacControlWrites.clear();
	EXPECT(pair.StopDma() == ResultStatus::ok);
	EXPECT((simDac1.CR & bothTriggers) == 0);
	EXPECT((simDac1.CR & DAC_CR_DMAEN1) == 0);
	EXPECT((simDac1.CR & DAC_CR_DMAUDRIE1) == 0);
	EXPECT((simDac1.CR & bothEnables) == bothEnables);
	EXPECT((SimChannel(DMA1, 0).CCR & DMA_CCR_EN) == 0);
	EXPECT_EQ(CountClearingWrites(bothTriggers | DAC_CR_DMAEN1 | DAC_CR_DMAUDRIE1), 1U);
	EXPECT_EQ(simDacControlWrites.size(), 1U);
}


// An underrun that comes after StopDma() is not reported: the interrupt is disabled in the same write that stops the request.
void TestUnderrunAfterStopIsNotReported() {
	ResetModels();
	DmaAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(WordDmaParameters(true)) == ResultStatus::ok);
	DacPairAdapterG4 pair(DAC1);
	pair.SetDma(&dma);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	uint32 words[4] = { 1U, 2U, 3U, 4U };
	EXPECT(pair.WriteContinuous(words, 4) == ResultStatus::ok);
	EXPECT(pair.StopDma() == ResultStatus::ok);

	int reportCount = 0;
	pair.onError = [&reportCount](DacPairAdapterG4::Error) -> void {
		reportCount++;
	};

	simDac1.SR |= DAC_SR_DMAUDR1;
	pair.IrqHandler();
	EXPECT_EQ(reportCount, 0);
}


void TestSingleChannelDacIsRefused() {
	ResetModels();
	DacPairAdapterG4 pair(DAC2);

	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::notSupported);
	EXPECT_EQ(simDac2.CR, 0U);
	EXPECT_EQ(simDac2.SR, 0U);
	EXPECT_EQ(simDac2.DHR12R1, 0U);
	EXPECT_EQ(simDac2.DHR12R2, 0U);
	EXPECT_EQ(simDac2.DHR12RD, 0U);
	EXPECT(pair.Write(0x123, 0x456) == ResultStatus::noInit);
	EXPECT_EQ(simDac2.DHR12RD, 0U);
}


void TestCallsBeforeParameters() {
	ResetModels();
	DmaAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(WordDmaParameters(true)) == ResultStatus::ok);
	DacPairAdapterG4 pair(DAC1);
	pair.SetDma(&dma);
	uint32 words[4] = { 1U, 2U, 3U, 4U };

	EXPECT(pair.Write(0x123, 0x456) == ResultStatus::noInit);
	EXPECT(pair.WriteContinuous(words, 4) == ResultStatus::noInit);
	EXPECT(pair.StopDma() == ResultStatus::noInit);
	EXPECT(pair.Enable() == ResultStatus::noInit);
	EXPECT(pair.Disable() == ResultStatus::noInit);
	EXPECT_EQ(simDac1.CR, 0U);
	EXPECT_EQ(simDac1.DHR12RD, 0U);
	EXPECT_EQ(SimChannel(DMA1, 0).CNDTR, 0U);
}


void TestFailedInitializationEnablesNothing() {
	ResetModels();
	DacPairAdapterG4 pair(DAC1);
	int hookCount = 0;
	pair.beforePeripheryInitialization = [&hookCount]() -> ResultStatus {
		hookCount++;
		return ResultStatus::error;
	};

	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::error);
	EXPECT_EQ(hookCount, 1);
	EXPECT((simDac1.CR & bothEnables) == 0);
	EXPECT(pair.Write(0x123, 0x456) == ResultStatus::noInit);
}


void TestUnderrunIsReportedOnce() {
	ResetModels();
	DmaAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(WordDmaParameters(true)) == ResultStatus::ok);
	DacPairAdapterG4 pair(DAC1);
	pair.SetDma(&dma);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	uint32 words[4] = { 1U, 2U, 3U, 4U };
	EXPECT(pair.WriteContinuous(words, 4) == ResultStatus::ok);

	int reportCount = 0;
	DacPairAdapterG4::Error reported = DacPairAdapterG4::Error::None;
	pair.onError = [&reportCount, &reported](DacPairAdapterG4::Error error) -> void {
		reportCount++;
		reported = error;
	};

	simDac1.SR |= DAC_SR_DMAUDR1;
	pair.IrqHandler();
	EXPECT_EQ(reportCount, 1);
	EXPECT(reported == DacPairAdapterG4::Error::DmaUnderrun);
	EXPECT((simDac1.SR & DAC_SR_DMAUDR1) == 0);

	pair.IrqHandler();
	EXPECT_EQ(reportCount, 1);
}


// The output enables of both channels change in one write each way, and the startup delay follows the write.
void TestEnableAndDisableWriteOnce() {
	ResetModels();
	DacPairAdapterG4 pair(DAC1);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	EXPECT(pair.Disable() == ResultStatus::ok);

	simDacControlWrites.clear();
	EXPECT(pair.Enable() == ResultStatus::ok);
	EXPECT_EQ(simDacControlWrites.size(), 1U);
	EXPECT_EQ(CountSettingWrites(bothEnables), 1U);
	EXPECT((simDac1.CR & bothEnables) == bothEnables);

	simDacControlWrites.clear();
	EXPECT(pair.Disable() == ResultStatus::ok);
	EXPECT_EQ(simDacControlWrites.size(), 1U);
	EXPECT_EQ(CountClearingWrites(bothEnables), 1U);
	EXPECT((simDac1.CR & bothEnables) == 0);
}


// While an output is enabled, SetParameters() returns busy before any write, so the new trigger is not silently dropped.
void TestSetParametersIsRefusedWhileAnOutputIsEnabled() {
	ResetModels();
	DacPairAdapterG4 pair(DAC1);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	uint32 crBefore = simDac1.CR;
	simDacControlWrites.clear();

	DacPairAdapterG4::Parameters changed;
	changed.triggerSource = DacPairAdapterG4::TriggerSource::Timer6Trigger;
	EXPECT(pair.SetParameters(changed) == ResultStatus::busy);
	EXPECT(simDacControlWrites.empty());
	EXPECT_EQ(simDac1.CR, crBefore);
	EXPECT_EQ(simDac1.CR & DAC_CR_TSEL1, LL_DAC_TRIG_EXT_TIM1_TRGO);

	EXPECT(pair.Disable() == ResultStatus::ok);
	EXPECT(pair.SetParameters(changed) == ResultStatus::ok);
	EXPECT_EQ(simDac1.CR & DAC_CR_TSEL1, LL_DAC_TRIG_EXT_TIM6_TRGO);
	EXPECT_EQ((simDac1.CR & DAC_CR_TSEL2) >> 16, LL_DAC_TRIG_EXT_TIM6_TRGO);
}


// A refused SetParameters() does not replace the stored parameters.
void TestRefusedParametersKeepTheStoredOnes() {
	ResetModels();
	PairStateProbe pair(DAC1);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	EXPECT(pair.Disable() == ResultStatus::ok);

	DacPairAdapterG4::Parameters changed;
	changed.triggerSource = DacPairAdapterG4::TriggerSource::Timer6Trigger;
	pair.beforePeripheryInitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	EXPECT(pair.SetParameters(changed) == ResultStatus::error);
	EXPECT_EQ(pair.Stored().triggerSource.Get(), LL_DAC_TRIG_EXT_TIM1_TRGO);
}


void TestDeinitialization() {
	ResetModels();
	DmaAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(WordDmaParameters(true)) == ResultStatus::ok);
	PairStateProbe pair(DAC1);
	pair.SetDma(&dma);
	EXPECT(pair.SetParameters(TimerParameters()) == ResultStatus::ok);
	uint32 words[4] = { 1U, 2U, 3U, 4U };
	EXPECT(pair.WriteContinuous(words, 4) == ResultStatus::ok);

	int beforeCount = 0;
	bool afterSawDeinitialized = false;
	pair.beforePeripheryDeinitialization = [&beforeCount]() -> ResultStatus {
		beforeCount++;
		return ResultStatus::ok;
	};
	pair.afterPeripheryDeinitialization = [&afterSawDeinitialized, &pair]() -> ResultStatus {
		afterSawDeinitialized = pair.State() == IAdapter::PeripheryState::deinitialized;
		return ResultStatus::ok;
	};

	EXPECT(pair.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(beforeCount, 1);
	EXPECT(afterSawDeinitialized);
	EXPECT((simDac1.CR & pairControlBits) == 0);
	EXPECT((SimChannel(DMA1, 0).CCR & DMA_CCR_EN) != 0);
	EXPECT(simDacDeInitCalls.empty());
	EXPECT(pair.Write(0x123, 0x456) == ResultStatus::noInit);
}


}


int main() {
	TestPack();
	TestWriteIsOneWordInTheDualRegister();
	TestBothChannelsTakeTheTrigger();
	TestWriteContinuousStartsOneDma();
	TestWriteContinuousRefusesTheDma();
	TestStopClearsBothTriggers();
	TestUnderrunAfterStopIsNotReported();
	TestSingleChannelDacIsRefused();
	TestCallsBeforeParameters();
	TestFailedInitializationEnablesNothing();
	TestUnderrunIsReportedOnce();
	TestEnableAndDisableWriteOnce();
	TestSetParametersIsRefusedWhileAnOutputIsEnabled();
	TestRefusedParametersKeepTheStoredOnes();
	TestDeinitialization();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDacPairAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDacPairAdapterG4: all checks passed\n");
	return 0;
}
