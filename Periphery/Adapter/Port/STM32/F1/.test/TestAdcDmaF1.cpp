#define VHAL_STM32_F1_DMA

#include <VHAL.h>
#include <Stm32F1AdcSim.h>
#include <Stm32F1DmaSim.h>
#include <Adapter/Port/STM32/F1/ADCAdapterF1.h>
#include <Adapter/Port/STM32/F1/DMAAdapterF1.h>
#include <cstdint>
#include <cstdio>


// Host tests of the regular-group DMA path of the F1 ADC adapter (RM0008 section 11.8, "DMA request"). The ADC register model is
// in shim/Stm32F1AdcSim.h and the DMA model in shim/Stm32F1DmaSim.h. Only ADC1 and ADC3 have a DMA request (RM0008 11.8 and the
// DMA field of 11.12.3): ADC1 is on channel 1 of DMA1 (RM0008 13.3.7, Table 78) and ADC3 on channel 5 of DMA2 (Table 79).
// The F1 has no DDS bit and no overrun flag in its ADC (RM0008 11.12.1 and 11.12.3), so a normal DMA clears the ADC's DMA bit
// at its transfer complete, and a DMA error is reported as an overrun.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDmaF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


uint32 AddressOf(const void *address) {
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(address));
}


void ResetCase() {
	simAdc1 = ADC_TypeDef();
	simAdc2 = ADC_TypeDef();
	simAdc3 = ADC_TypeDef();
	simCalibrationStalls = false;
	simRegularStartsFromAdonWrite = 0;
	SimResetDma(DMA1);
	SimResetDma(DMA2);
	simAhbEnabled = LL_AHB1_GRP1_PERIPH_DMA1 | LL_AHB1_GRP1_PERIPH_DMA2;
}


// The ADC's DMA request bit (CR2.DMA, RM0008 11.12.3).
bool AdcDmaBitSet(ADC_TypeDef *adc) {
	return (static_cast<uint32>(adc->CR2) & ADC_CR2_DMA) != 0U;
}


// The ADC is on when ADON is set (RM0008 11.12.3).
bool AdcOn(ADC_TypeDef *adc) {
	return (static_cast<uint32>(adc->CR2) & ADC_CR2_ADON) != 0U;
}


// The end-of-conversion interrupt enable (CR1.EOSIE, RM0008 11.12.2).
bool AdcEndInterruptOn(ADC_TypeDef *adc) {
	return (adc->CR1 & ADC_CR1_EOSIE) != 0U;
}


// An adapter that exposes its state, as a caller can only read it through the port.
class DmaProbeAdapterF1 : public ADCAdapterF1 {
public:
	DmaProbeAdapterF1(ADC_TypeDef *adc): ADCAdapterF1(adc) { }

	ResultStatus State() const {
		return state;
	}
};



// The DMA of the regular data: a request, peripheral to memory, a fixed peripheral address that increments in memory, and the
// width of one sample. The F1 has 12-bit samples only, so the width is a halfword.
DMAAdapterF1::Parameters RegularDataParameters(DMAAdapterF1::DMAPeripheralOption request, DMAAdapterF1::DataWidth width, bool circular) {
	DMAAdapterF1::Parameters parameters;
	parameters.peripheral = request;
	parameters.direction = DMAAdapterF1::Direction::PeripheralToMemory;
	parameters.addressMode = DMAAdapterF1::AddressMode::FixedToIncrementing;
	parameters.dataWidth = width;
	parameters.circularMode = circular;
	return parameters;
}



// A software-triggered regular group of one channel, in the continuous or single mode.
ResultStatus ConfigureSoftwareGroup(DmaProbeAdapterF1 &adapter, ADCAdapterF1::ContinuousMode continuousMode) {
	ADCAdapterF1::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterF1::TriggerSource::Software;
	parameters.continuousMode = continuousMode;
	return adapter.ConfigRegularGroup(parameters, { { 1, 1000 } });
}



// Starts a DMA read of four samples on the ADC, with the DMA as it is set by the caller. The start must return expected, and
// nothing may be started: no DMA channel is enabled, the ADC is not on, its DMA bit is clear and the adapter is ready.
bool RefusedStartLeavesHardwareAlone(ADC_TypeDef *adc, DMAAdapterF1 &dma, ResultStatus expected) {
	DmaProbeAdapterF1 adapter(adc);
	adapter.SetDMA(&dma);
	if (ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) != ResultStatus::ok) {
		return false;
	}

	uint16 buffer[4] = { 0, 0, 0, 0 };
	if (adapter.ReadArrayAsync(buffer, 4) != expected) {
		return false;
	}
	for (const DMA_Channel_TypeDef &channel : DMA1->channels) {
		if ((channel.CCR & DMA_CCR_EN) != 0U) {
			return false;
		}
	}
	for (const DMA_Channel_TypeDef &channel : DMA2->channels) {
		if ((channel.CCR & DMA_CCR_EN) != 0U) {
			return false;
		}
	}
	if (AdcOn(adc) || AdcDmaBitSet(adc)) {
		return false;
	}
	return adapter.State() == ResultStatus::ready;
}



void TestRegularDmaStartsFromDataRegisterIntoBuffer() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(DMA1->channels[0].CPAR == AddressOf(&simAdc1.DR));
	EXPECT(DMA1->channels[0].CMAR == AddressOf(buffer));
	EXPECT(DMA1->channels[0].CNDTR == 4U);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) != 0U);
	EXPECT(AdcDmaBitSet(ADC1));
	EXPECT(!AdcEndInterruptOn(ADC1));
	EXPECT(adapter.State() == ResultStatus::busy);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::busy);
}



// RM0008 has no DDS bit on the F1, so the ADC's request is the same for both modes. The channel takes the mode of the DMA:
// a normal DMA is not circular, and a circular DMA is. The ADC's request is set in both.
void TestRegularDmaChannelModeFollowsCircularMode() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_CIRC) == 0U);
	EXPECT(AdcDmaBitSet(ADC1));

	adapter.AbortRegular();
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, true)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_CIRC) != 0U);
	EXPECT(AdcDmaBitSet(ADC1));
}



// A normal DMA that completes clears the ADC's DMA bit, so the next start begins clean (no DDS on the F1). One Conversion is
// reported and the adapter is ready.
void TestNormalDmaCompletionClearsAdcRequest() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	int conversions = 0;
	ADCAdapterF1::Irq seenIrq = ADCAdapterF1::Irq::Watchdog;
	adapter.SetOnInterrupt([&](ADCAdapterF1::Irq irqType, uint8) {
		conversions++;
		seenIrq = irqType;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	SimRaiseFlag(DMA1, 1, 1);
	dma.IrqHandler();

	EXPECT(conversions == 1);
	EXPECT(seenIrq == ADCAdapterF1::Irq::Conversion);
	EXPECT(!AdcDmaBitSet(ADC1));
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A circular DMA does not complete: its transfer complete gives one Conversion and the ADC keeps its request.
void TestCircularDmaCompletionKeepsAdcRequest() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	int conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterF1::Irq, uint8) {
		conversions++;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	SimRaiseFlag(DMA1, 1, 1);
	dma.IrqHandler();

	EXPECT(conversions == 1);
	EXPECT(AdcDmaBitSet(ADC1));
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A DMA transfer error reports Error::Overrun once, the channel is off, the ADC's request is cleared and the adapter is ready.
void TestRegularDmaErrorReportsOverrunOnce() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	int errors = 0;
	int conversions = 0;
	ADCAdapterF1::Error seenError = ADCAdapterF1::Error::None;
	adapter.SetOnError([&](ADCAdapterF1::Error errorType) {
		errors++;
		seenError = errorType;
	});
	adapter.SetOnInterrupt([&](ADCAdapterF1::Irq, uint8) {
		conversions++;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	SimRaiseFlag(DMA1, 1, 3);
	dma.IrqHandler();

	EXPECT(errors == 1);
	EXPECT(seenError == ADCAdapterF1::Error::Overrun);
	EXPECT(conversions == 0);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) == 0U);
	EXPECT(!AdcDmaBitSet(ADC1));
	EXPECT(adapter.State() == ResultStatus::ready);
}



// ADC2 has no DMA request (RM0008 11.8), so a DMA attached to it is refused with notSupported before anything is started.
void TestRegularDmaAdc2IsNotSupported() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(RefusedStartLeavesHardwareAlone(ADC2, dma, ResultStatus::notSupported));
}



// ADC1 takes the request of DMA1 channel 1 and ADC3 the request of DMA2 channel 5. Each start reads its own data register.
void TestRegularDmaAcceptsAdc1AndAdc3WithTheirRequests() {
	ResetCase();
	DMAAdapterF1 dma1(DMA1, 1);
	EXPECT(dma1.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter1(ADC1);
	adapter1.SetDMA(&dma1);
	EXPECT(ConfigureSoftwareGroup(adapter1, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);
	uint16 buffer1[4] = { 0, 0, 0, 0 };
	EXPECT(adapter1.ReadArrayAsync(buffer1, 4) == ResultStatus::ok);
	EXPECT(DMA1->channels[0].CPAR == AddressOf(&simAdc1.DR));

	ResetCase();
	DMAAdapterF1 dma3(DMA2, 5);
	EXPECT(dma3.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc3, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter3(ADC3);
	adapter3.SetDMA(&dma3);
	EXPECT(ConfigureSoftwareGroup(adapter3, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);
	uint16 buffer3[4] = { 0, 0, 0, 0 };
	EXPECT(adapter3.ReadArrayAsync(buffer3, 4) == ResultStatus::ok);
	EXPECT(DMA2->channels[4].CPAR == AddressOf(&simAdc3.DR));
	EXPECT(DMA2->channels[4].CNDTR == 4U);
	EXPECT((DMA2->channels[4].CCR & DMA_CCR_EN) != 0U);
	EXPECT(AdcDmaBitSet(ADC3));
}



// Each refusal of CheckDma() returns invalidParameter before anything is written: the wrong request, the wrong instance for the
// request, a memory-to-peripheral direction, a changing peripheral address, and a byte item at 12 bits.
void TestRegularDmaRefusalsStartNothingAndStayReady() {
	ResetCase();
	// SPI1 RX is wired to channel 2 of DMA1 (RM0008 Table 78), so the request is set on that channel.
	DMAAdapterF1 dmaSpi(DMA1, 2);
	EXPECT(dmaSpi.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Spi1Rx, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(RefusedStartLeavesHardwareAlone(ADC1, dmaSpi, ResultStatus::invalidParameter));

	ResetCase();
	DMAAdapterF1 dmaAdc3(DMA2, 5);
	EXPECT(dmaAdc3.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc3, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(RefusedStartLeavesHardwareAlone(ADC1, dmaAdc3, ResultStatus::invalidParameter));

	ResetCase();
	DMAAdapterF1 dmaAdc1(DMA1, 1);
	EXPECT(dmaAdc1.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(RefusedStartLeavesHardwareAlone(ADC3, dmaAdc1, ResultStatus::invalidParameter));

	ResetCase();
	DMAAdapterF1 dmaToPeripheral(DMA1, 1);
	DMAAdapterF1::Parameters memoryToPeripheral = RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false);
	memoryToPeripheral.direction = DMAAdapterF1::Direction::MemoryToPeripheral;
	EXPECT(dmaToPeripheral.SetParameters(memoryToPeripheral) == ResultStatus::ok);
	EXPECT(RefusedStartLeavesHardwareAlone(ADC1, dmaToPeripheral, ResultStatus::invalidParameter));

	ResetCase();
	DMAAdapterF1 dmaIncrementing(DMA1, 1);
	DMAAdapterF1::Parameters incrementingPeripheral = RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false);
	incrementingPeripheral.addressMode = DMAAdapterF1::AddressMode::IncrementingToFixed;
	EXPECT(dmaIncrementing.SetParameters(incrementingPeripheral) == ResultStatus::ok);
	EXPECT(RefusedStartLeavesHardwareAlone(ADC1, dmaIncrementing, ResultStatus::invalidParameter));

	ResetCase();
	DMAAdapterF1 dmaByte(DMA1, 1);
	EXPECT(dmaByte.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B8, false)) == ResultStatus::ok);
	EXPECT(RefusedStartLeavesHardwareAlone(ADC1, dmaByte, ResultStatus::invalidParameter));
}



// A pointer that is no instance of the device has no DMA request, so the start is refused.
void TestRegularDmaRefusesAPointerThatIsNoInstance() {
	ResetCase();
	ADC_TypeDef notAdc;
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(RefusedStartLeavesHardwareAlone(&notAdc, dma, ResultStatus::invalidParameter));
	EXPECT((notAdc.CR2 & ADC_CR2_DMA) == 0U);
}



// A refused start leaves the adapter ready, so the next start goes once the DMA is set right.
void TestRefusedStartTakesNextStartOnceDmaIsRight() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B8, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::invalidParameter);
	EXPECT(adapter.State() == ResultStatus::ready);

	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(DMA1->channels[0].CNDTR == 4U);
}



// AbortRegular stops the DMA channel and clears the ADC's DMA request.
void TestRegularDmaAbortStopsDmaAndClearsRequest() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) != 0U);

	adapter.AbortRegular();
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) == 0U);
	EXPECT(!AdcDmaBitSet(ADC1));
	EXPECT(adapter.State() == ResultStatus::ready);
}



// With no DMA set, the regular read is the interrupt path: the end-of-conversion interrupt is enabled and no DMA request is set.
void TestRegularWithoutDmaKeepsInterruptPath() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	adapter.SetDMA(nullptr);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) == 0U);
	EXPECT(!AdcDmaBitSet(ADC1));
	EXPECT(AdcEndInterruptOn(ADC1));
}



// After a normal DMA read has completed, its transfer complete has cleared CR2.DMA. AbortRegular then has no DMA bit to clear, and
// its write must not change nothing in CR2 while ADON is on: that write would start a conversion (RM0008 11.12.3, ADON).
void TestAbortAfterCompletedNormalDmaStartsNoConversion() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	SimRaiseFlag(DMA1, 1, 1);
	dma.IrqHandler();
	EXPECT(!AdcDmaBitSet(ADC1));
	EXPECT(AdcOn(ADC1));

	uint32 startsBefore = simRegularStartsFromAdonWrite;
	adapter.AbortRegular();
	EXPECT(simRegularStartsFromAdonWrite == startsBefore);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// AbortRegular with a DMA set but never started, on an ADC that is on: the request is clear, so nothing changes in CR2 and no
// conversion may start.
void TestAbortWithDmaSetButNeverStartedStartsNoConversion() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Single) == ResultStatus::ok);
	simAdc1.CR2 |= ADC_CR2_ADON;
	EXPECT(!AdcDmaBitSet(ADC1));

	uint32 startsBefore = simRegularStartsFromAdonWrite;
	adapter.AbortRegular();
	EXPECT(simRegularStartsFromAdonWrite == startsBefore);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A continuous interrupt read keeps its end-of-conversion interrupt on after the group ends. A DMA start after it must turn that
// interrupt off, or each conversion would be taken twice.
void TestRegularDmaAfterContinuousInterruptReadStartsWithEndInterruptOff() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterF1::ContinuousMode::Continuous) == ResultStatus::ok);

	int conversions = 0;
	adapter.SetOnInterrupt([&](ADCAdapterF1::Irq, uint8) {
		conversions++;
	});

	uint16 sample[1] = { 0 };
	EXPECT(adapter.ReadArrayAsync(sample, 1) == ResultStatus::ok);
	simAdc1.SR |= ADC_SR_EOS;
	simAdc1.DR = 0x0ABC;
	adapter.IrqHandler();
	EXPECT(conversions == 1);
	EXPECT(AdcEndInterruptOn(ADC1));
	EXPECT(adapter.State() == ResultStatus::ready);

	adapter.SetDMA(&dma);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(!AdcEndInterruptOn(ADC1));
	EXPECT(AdcDmaBitSet(ADC1));
}



// An external regular trigger is armed with the DMA request (RM0008 11.12.3, EXTTRIG). A normal DMA that completes clears the request
// and EXTTRIG together, so no later event converts for a read that has ended.
void TestRegularDmaExternalTriggerArmsAndNormalCompletionDisarms() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	ADCAdapterF1::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterF1::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(AdcDmaBitSet(ADC1));
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == ADC_CR2_EXTTRIG);

	SimRaiseFlag(DMA1, 1, 1);
	dma.IrqHandler();

	EXPECT(!AdcDmaBitSet(ADC1));
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
	EXPECT(adapter.State() == ResultStatus::ready);
}


// A circular DMA does not complete, so EXTTRIG stays armed with the request until AbortRegular.
void TestRegularDmaExternalTriggerCircularCompletionKeepsArmed() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	ADCAdapterF1::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterF1::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	SimRaiseFlag(DMA1, 1, 1);
	dma.IrqHandler();

	EXPECT(AdcDmaBitSet(ADC1));
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == ADC_CR2_EXTTRIG);

	adapter.AbortRegular();
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
}


// A normal transfer ends the read whatever the continuous mode, so it clears EXTTRIG in continuous mode too.
void TestRegularDmaExternalTriggerNormalCompletionDisarmsInContinuousMode() {
	ResetCase();
	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterF1::Peripheral::Adc1, DMAAdapterF1::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterF1 adapter(ADC1);
	adapter.SetDMA(&dma);
	ADCAdapterF1::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterF1::TriggerSource::Timer1Channel1;
	parameters.continuousMode = ADCAdapterF1::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == ADC_CR2_EXTTRIG);

	SimRaiseFlag(DMA1, 1, 1);
	dma.IrqHandler();

	EXPECT(!AdcDmaBitSet(ADC1));
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTTRIG) == 0U);
}


} // namespace


int main() {
	TestRegularDmaExternalTriggerNormalCompletionDisarmsInContinuousMode();
	TestRegularDmaStartsFromDataRegisterIntoBuffer();
	TestRegularDmaChannelModeFollowsCircularMode();
	TestNormalDmaCompletionClearsAdcRequest();
	TestCircularDmaCompletionKeepsAdcRequest();
	TestRegularDmaErrorReportsOverrunOnce();
	TestRegularDmaAdc2IsNotSupported();
	TestRegularDmaAcceptsAdc1AndAdc3WithTheirRequests();
	TestRegularDmaRefusalsStartNothingAndStayReady();
	TestRegularDmaRefusesAPointerThatIsNoInstance();
	TestRefusedStartTakesNextStartOnceDmaIsRight();
	TestRegularDmaAbortStopsDmaAndClearsRequest();
	TestRegularWithoutDmaKeepsInterruptPath();
	TestRegularDmaAfterContinuousInterruptReadStartsWithEndInterruptOff();
	TestAbortAfterCompletedNormalDmaStartsNoConversion();
	TestAbortWithDmaSetButNeverStartedStartsNoConversion();
	TestRegularDmaExternalTriggerArmsAndNormalCompletionDisarms();
	TestRegularDmaExternalTriggerCircularCompletionKeepsArmed();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all F1 ADC DMA checks passed\n");
	return 0;
}
