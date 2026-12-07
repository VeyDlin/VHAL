#define VHAL_STM32_G0_DMA

#include <VHAL.h>
#include <Stm32G0AdcSim.h>
#include <Stm32G0DmaSim.h>
#include <Adapter/Port/STM32/G0/ADCAdapterG0.h>
#include <Adapter/Port/STM32/G0/DMAAdapterG0.h>
#include <cstdint>
#include <cstdio>


// Host tests of the regular-group DMA path of the G0 ADC adapter (RM0444 section 15.5.5, "Managing converted data using the DMA").
// The ADC register model is in shim/Stm32G0AdcSim.h and the DMA model in shim/Stm32G0DmaSim.h. The DMA is set up through its own
// adapter, as a caller does, on channel 1 of DMA1, which is index 0 of the model's channel arrays.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDmaG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)


uint32 AddressOf(const void *address) {
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(address));
}


void ResetCase() {
	simAdc1 = ADC_TypeDef();
	simDma1 = DMA_TypeDef();
	simDmaModeAtStart = 0;
	simStopCompletes = true;
	simStopPollsToFinish = 0;
	simStopPollsLeft = 0;
	simRegularStops = 0;
	simDisableCompletes = true;
}



// An adapter with a chosen resolution and data alignment, set as a caller sets them through SetParameters(). The state is read here.
class DmaProbeAdapterG0 : public ADCAdapterG0 {
public:
	DmaProbeAdapterG0(ADC_TypeDef *adc, ADCAdapterG0::Resolution resolutionValue, ADCAdapterG0::DataAlignment alignment): ADCAdapterG0(adc) {
		parameters.resolution = resolutionValue;
		parameters.dataAlignment = alignment;
	}

	ResultStatus State() const {
		return state;
	}
};



// The DMA of the regular data: channel 1 of DMA1, the request of ADC1, peripheral to memory, a fixed peripheral address that
// increments in memory, and the width of one sample.
DMAAdapterG0::Parameters RegularDataParameters(DMAAdapterG0::DataWidth width, bool circular) {
	DMAAdapterG0::Parameters parameters;
	parameters.peripheral = DMAAdapterG0::Peripheral::Adc1;
	parameters.direction = DMAAdapterG0::Direction::PeripheralToMemory;
	parameters.addressMode = DMAAdapterG0::AddressMode::FixedToIncrementing;
	parameters.dataWidth = width;
	parameters.circularMode = circular;
	return parameters;
}



// A software-triggered regular group of one channel. The continuous mode is the ADC's own, and it does not choose the DMA request mode.
ResultStatus ConfigureSoftwareGroup(DmaProbeAdapterG0 &adapter, ADCAdapterG0::ContinuousMode continuous) {
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = continuous;
	return adapter.ConfigRegularGroup(parameters, { { 1, 1000 } });
}



// A start the adapter must refuse, with the DMA set to refused and the ADC to the resolution and alignment given. When readyAfter is
// set, the DMA is then set to goodWidth and the same adapter takes the next start.
struct RefusalCase {
	DMAAdapterG0::Parameters refused;
	ADCAdapterG0::Resolution resolution;
	ADCAdapterG0::DataAlignment alignment;
	DMAAdapterG0::DataWidth goodWidth;
	bool readyAfter;
};



// Runs one refused start. The start returns invalidParameter, the DMA channel and the ADC stay off, and no DMA request is set.
bool RefusedStartLeavesHardwareAlone(const RefusalCase &refusal) {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	if (dma.SetParameters(refusal.refused) != ResultStatus::ok) {
		return false;
	}

	DmaProbeAdapterG0 adapter(ADC1, refusal.resolution, refusal.alignment);
	adapter.SetDMA(&dma);
	if (ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) != ResultStatus::ok) {
		return false;
	}

	uint16 buffer[4] = { 0, 0, 0, 0 };
	if (adapter.ReadArrayAsync(buffer, 4) != ResultStatus::invalidParameter) {
		return false;
	}
	if ((DMA1->CCR[0] & DMA_CCR_EN) != 0U) {
		return false;
	}
	if ((simAdc1.CR & ADC_CR_ADEN) != 0U || (simAdc1.CR & ADC_CR_ADSTART) != 0U) {
		return false;
	}
	if ((simAdc1.CFGR1 & (ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG)) != 0U) {
		return false;
	}
	if (adapter.State() != ResultStatus::ready) {
		return false;
	}

	if (!refusal.readyAfter) {
		return true;
	}

	if (dma.SetParameters(RegularDataParameters(refusal.goodWidth, false)) != ResultStatus::ok) {
		return false;
	}
	return adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok;
}



// A 12-bit sample is a halfword: the DMA starts from the data register into the buffer, the count is in halfwords, and the ADC's
// DMA request is set. No end-of-conversion interrupt is enabled, because the DMA takes the data.
void TestRegularDmaStartsFromDataRegisterIntoBuffer() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(DMA1->CPAR[0] == AddressOf(&simAdc1.DR));
	EXPECT(DMA1->CMAR[0] == AddressOf(buffer));
	EXPECT(DMA1->CNDTR[0] == 4U);
	EXPECT((DMA1->CCR[0] & DMA_CCR_EN) != 0U);
	EXPECT((simAdc1.CFGR1 & ADC_CFGR1_DMAEN) != 0U);
	EXPECT((simAdc1.IER & ADC_IER_EOCIE) == 0U);
	EXPECT(adapter.State() == ResultStatus::busy);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::busy);
}



// A 6-bit sample is one byte: the count is in bytes, the same as the size.
void TestRegularDmaSixBitStartsOneByteEachSample() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B8, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B6, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(DMA1->CPAR[0] == AddressOf(&simAdc1.DR));
	EXPECT(DMA1->CMAR[0] == AddressOf(buffer));
	EXPECT(DMA1->CNDTR[0] == 4U);
	EXPECT((simAdc1.CFGR1 & ADC_CFGR1_DMAEN) != 0U);
}



// The request mode follows the DMA's circular mode and not the ADC's continuous mode. The ADC here is continuous, the case that
// wrongly took the circular request before. A normal DMA takes the one-shot request (DMAEN only); a circular DMA takes the circular
// request (DMAEN and DMACFG). RM0444 section 15.5.5.
void TestRegularDmaRequestModeFollowsCircularMode() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Continuous) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_LIMITED);
	EXPECT(simDmaModeAtStart == LL_ADC_REG_DMA_TRANSFER_LIMITED);

	adapter.AbortRegular();
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, true)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_UNLIMITED);
	EXPECT(simDmaModeAtStart == LL_ADC_REG_DMA_TRANSFER_UNLIMITED);
}



// After a normal DMA read has completed, the ADC's request is off for a synchronous read: DMAEN and DMACFG are clear when the
// conversion starts, because the one-shot DMA froze the data register (RM0444 section 15.5.5). The bits are cleared while the ADC is
// enabled, through a stop and a disable (RM0444 section 15.12.4), and the read does not restore them.
void TestSynchronousReadAfterDmaRunsWithRequestOff() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 1);
	dma.IrqHandler();
	EXPECT(adapter.State() == ResultStatus::ready);

	simAdc1.DR = 0x0ABC;
	uint16 sample[1] = { 0 };
	EXPECT(adapter.ReadArray(sample, 1) == ResultStatus::ok);
	EXPECT(simDmaModeAtStart == 0U);
	EXPECT(sample[0] == 0x0ABC);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_NONE);
	EXPECT((simAdc1.CR & ADC_CR_ADEN) != 0U);
}



// The request mode is written while the ADC is enabled: the bits are changed through a stop and a disable, the ADC is enabled again,
// and the DMA starts with the mode of its circular mode (RM0444 section 15.12.4). A write that the hardware drops would leave the
// bits unset here.
void TestRegularDmaRequestModeWithEnabledAdc() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);
	simAdc1.CR |= ADC_CR_ADEN;

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_LIMITED);
	EXPECT(simDmaModeAtStart == LL_ADC_REG_DMA_TRANSFER_LIMITED);
	EXPECT((simAdc1.CR & ADC_CR_ADEN) != 0U);
}



// A read that is not a DMA read clears the request of an enabled ADC and starts with it off. The DMA of the earlier read is ended by
// the transfer-complete interrupt, so the adapter is ready and the request is still set when the interrupt read starts.
void TestRegularWithoutDmaClearsRequestOfEnabledAdc() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 1);
	dma.IrqHandler();
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_LIMITED);
	// The transfer complete of a normal DMA ends the group (RM0444 section 15.3.14): ADSTART is clear for the interrupt read that follows.
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) == 0U);

	adapter.SetDMA(nullptr);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_NONE);
	EXPECT((simAdc1.CR & ADC_CR_ADEN) != 0U);
	EXPECT((simAdc1.IER & ADC_IER_EOCIE) != 0U);
}



// Each refusal of CheckDma() returns invalidParameter before anything is written, and the adapter takes the next start once the
// DMA is set right.
void TestRegularDmaRefusalsStartNothingAndStayReady() {
	DMAAdapterG0::Parameters memoryToPeripheral = RegularDataParameters(DMAAdapterG0::DataWidth::B16, false);
	memoryToPeripheral.direction = DMAAdapterG0::Direction::MemoryToPeripheral;

	DMAAdapterG0::Parameters incrementingPeripheral = RegularDataParameters(DMAAdapterG0::DataWidth::B16, false);
	incrementingPeripheral.addressMode = DMAAdapterG0::AddressMode::IncrementingToFixed;

	DMAAdapterG0::Parameters otherRequest = RegularDataParameters(DMAAdapterG0::DataWidth::B16, false);
	otherRequest.peripheral = DMAAdapterG0::Peripheral::Usart1Rx;

	DMAAdapterG0::Parameters byteAt12Bits = RegularDataParameters(DMAAdapterG0::DataWidth::B8, false);

	DMAAdapterG0::Parameters halfwordAt8Bits = RegularDataParameters(DMAAdapterG0::DataWidth::B16, false);

	DMAAdapterG0::Parameters byteAt6BitsLeft = RegularDataParameters(DMAAdapterG0::DataWidth::B8, false);

	EXPECT(RefusedStartLeavesHardwareAlone({ memoryToPeripheral, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right, DMAAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ incrementingPeripheral, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right, DMAAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ otherRequest, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right, DMAAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ byteAt12Bits, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right, DMAAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ halfwordAt8Bits, ADCAdapterG0::Resolution::B8, ADCAdapterG0::DataAlignment::Right, DMAAdapterG0::DataWidth::B8, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ byteAt6BitsLeft, ADCAdapterG0::Resolution::B6, ADCAdapterG0::DataAlignment::Left, DMAAdapterG0::DataWidth::B8, false }));
}



// The G0 has one ADC, so a pointer that is not ADC1 has no DMA request, and the DMA refuses it before anything is started.
void TestRegularDmaRefusesAPointerThatIsNoInstance() {
	ResetCase();
	ADC_TypeDef notAdc;
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(&notAdc, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::invalidParameter);
	EXPECT((DMA1->CCR[0] & DMA_CCR_EN) == 0U);
	EXPECT((notAdc.CR & ADC_CR_ADEN) == 0U);
	EXPECT((notAdc.CFGR1 & (ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG)) == 0U);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// The transfer-complete interrupt of the DMA gives one Irq::Conversion, and the adapter is ready again.
void TestRegularDmaTransferCompleteGivesOneConversion() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	int conversions = 0;
	ADCAdapterG0::Irq seenIrq = ADCAdapterG0::Irq::Watchdog;
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq irqType, uint8) {
		conversions++;
		seenIrq = irqType;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 1);
	dma.IrqHandler();

	EXPECT(conversions == 1);
	EXPECT(seenIrq == ADCAdapterG0::Irq::Conversion);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A DMA transfer error reports Error::Overrun once, and the adapter is ready again.
void TestRegularDmaErrorReportsOverrunOnce() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	int errors = 0;
	int conversions = 0;
	ADCAdapterG0::Error seenError = ADCAdapterG0::Error::None;
	adapter.SetOnError([&](ADCAdapterG0::Error errorType) {
		errors++;
		seenError = errorType;
	});
	adapter.SetOnInterrupt([&](ADCAdapterG0::Irq, uint8) {
		conversions++;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 3);
	dma.IrqHandler();

	EXPECT(errors == 1);
	EXPECT(seenError == ADCAdapterG0::Error::Overrun);
	EXPECT(conversions == 0);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// AbortRegular stops the DMA channel and clears the ADC's DMA request, circular or not.
void TestRegularDmaAbortStopsDmaAndClearsRequest() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->CCR[0] & DMA_CCR_EN) != 0U);

	adapter.AbortRegular();
	EXPECT((DMA1->CCR[0] & DMA_CCR_EN) == 0U);
	EXPECT((simAdc1.CFGR1 & (ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG)) == 0U);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// With no DMA set, the regular read is the interrupt path: the end-of-conversion interrupt is enabled and no DMA request is set.
void TestRegularWithoutDmaKeepsInterruptPath() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	adapter.SetDMA(nullptr);
	EXPECT(ConfigureSoftwareGroup(adapter, ADCAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->CCR[0] & DMA_CCR_EN) == 0U);
	EXPECT((simAdc1.CFGR1 & (ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG)) == 0U);
	EXPECT((simAdc1.IER & ADC_IER_EOCIE) != 0U);
}


// A normal DMA read on a hardware trigger: its transfer complete stops the group (ADSTP, RM0444 section 15.3.14), so ADSTART is clear when
// the transfer is over. The stop is issued from the interrupt and does not wait.
void TestRegularDmaTransferCompleteStopsHardwareTriggeredGroup() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) != 0U);

	DMA1->ISR |= SimFlagBit(1, 1);
	dma.IrqHandler();
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) == 0U);
	EXPECT((simAdc1.CR & ADC_CR_ADSTP) == 0U);
	EXPECT(simRegularStops == 1U);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A circular DMA read on a hardware trigger keeps its group running after the transfer complete, until AbortRegular (the circular DMA
// never ends, so the group is not stopped there).
void TestRegularCircularDmaTransferCompleteKeepsGroupRunning() {
	ResetCase();
	DMAAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG0::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, ADCAdapterG0::Resolution::B12, ADCAdapterG0::DataAlignment::Right);
	adapter.SetDMA(&dma);
	ADCAdapterG0::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG0::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 1);
	dma.IrqHandler();
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) != 0U);
	EXPECT(simRegularStops == 0U);

	adapter.AbortRegular();
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) == 0U);
	EXPECT(adapter.State() == ResultStatus::ready);
}


} // namespace


int main() {
	TestRegularDmaTransferCompleteStopsHardwareTriggeredGroup();
	TestRegularCircularDmaTransferCompleteKeepsGroupRunning();
	TestRegularDmaStartsFromDataRegisterIntoBuffer();
	TestRegularDmaSixBitStartsOneByteEachSample();
	TestRegularDmaRequestModeFollowsCircularMode();
	TestSynchronousReadAfterDmaRunsWithRequestOff();
	TestRegularDmaRequestModeWithEnabledAdc();
	TestRegularWithoutDmaClearsRequestOfEnabledAdc();
	TestRegularDmaRefusalsStartNothingAndStayReady();
	TestRegularDmaRefusesAPointerThatIsNoInstance();
	TestRegularDmaTransferCompleteGivesOneConversion();
	TestRegularDmaErrorReportsOverrunOnce();
	TestRegularDmaAbortStopsDmaAndClearsRequest();
	TestRegularWithoutDmaKeepsInterruptPath();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 ADC DMA checks passed\n");
	return 0;
}
