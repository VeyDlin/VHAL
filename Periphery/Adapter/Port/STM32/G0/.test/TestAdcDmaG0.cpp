#define VHAL_STM32_G0_DMA

#include <VHAL.h>
#include <Stm32G0AdcSim.h>
#include <Stm32G0DmaSim.h>
#include <Adapter/Port/STM32/G0/AdcAdapterG0.h>
#include <Adapter/Port/STM32/G0/DmaAdapterG0.h>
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
class DmaProbeAdapterG0 : public AdcAdapterG0 {
public:
	DmaProbeAdapterG0(ADC_TypeDef *adc, AdcAdapterG0::Resolution resolutionValue, AdcAdapterG0::DataAlignment alignment): AdcAdapterG0(adc) {
		parameters.resolution = resolutionValue;
		parameters.dataAlignment = alignment;
	}

	ResultStatus State() const {
		return state;
	}
};



// The DMA of the regular data: channel 1 of DMA1, the request of ADC1, peripheral to memory, a fixed peripheral address that
// increments in memory, and the width of one sample.
DmaAdapterG0::Parameters RegularDataParameters(DmaAdapterG0::DataWidth width, bool circular) {
	DmaAdapterG0::Parameters parameters;
	parameters.peripheral = DmaAdapterG0::Peripheral::Adc1;
	parameters.direction = DmaAdapterG0::Direction::PeripheralToMemory;
	parameters.addressMode = DmaAdapterG0::AddressMode::FixedToIncrementing;
	parameters.dataWidth = width;
	parameters.circularMode = circular;
	return parameters;
}



// A software-triggered regular group of one channel. The continuous mode is the ADC's own, and it does not choose the DMA request mode.
ResultStatus ConfigureSoftwareGroup(DmaProbeAdapterG0 &adapter, AdcAdapterG0::ContinuousMode continuous) {
	AdcAdapterG0::RegularParameters parameters;
	parameters.triggerSource = AdcAdapterG0::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	parameters.continuousMode = continuous;
	return adapter.ConfigRegularGroup(parameters, { { 1, 1000 } });
}



// A start the adapter must refuse, with the DMA set to refused and the ADC to the resolution and alignment given. When readyAfter is
// set, the DMA is then set to goodWidth and the same adapter takes the next start.
struct RefusalCase {
	DmaAdapterG0::Parameters refused;
	AdcAdapterG0::Resolution resolution;
	AdcAdapterG0::DataAlignment alignment;
	DmaAdapterG0::DataWidth goodWidth;
	bool readyAfter;
};



// Runs one refused start. The start returns invalidParameter, the DMA channel and the ADC stay off, and no DMA request is set.
bool RefusedStartLeavesHardwareAlone(const RefusalCase &refusal) {
	ResetCase();
	DmaAdapterG0 dma(DMA1, 1);
	if (dma.SetParameters(refusal.refused) != ResultStatus::ok) {
		return false;
	}

	DmaProbeAdapterG0 adapter(ADC1, refusal.resolution, refusal.alignment);
	adapter.SetDma(&dma);
	if (ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) != ResultStatus::ok) {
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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B8, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B6, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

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
	DmaAdapterG0 dma(DMA1, 1);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Continuous) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_LIMITED);
	EXPECT(simDmaModeAtStart == LL_ADC_REG_DMA_TRANSFER_LIMITED);

	adapter.AbortRegular();
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, true)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_UNLIMITED);
	EXPECT(simDmaModeAtStart == LL_ADC_REG_DMA_TRANSFER_UNLIMITED);
}



// After a normal DMA read has completed, the ADC's request is off for a synchronous read: DMAEN and DMACFG are clear when the
// conversion starts, because the one-shot DMA froze the data register (RM0444 section 15.5.5). The bits are cleared while the ADC is
// enabled, through a stop and a disable (RM0444 section 15.12.4), and the read does not restore them.
void TestSynchronousReadAfterDmaRunsWithRequestOff() {
	ResetCase();
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);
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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 1);
	dma.IrqHandler();
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_LIMITED);
	// The transfer complete of a normal DMA ends the group (RM0444 section 15.3.14): ADSTART is clear for the interrupt read that follows.
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) == 0U);

	adapter.SetDma(nullptr);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_NONE);
	EXPECT((simAdc1.CR & ADC_CR_ADEN) != 0U);
	EXPECT((simAdc1.IER & ADC_IER_EOCIE) != 0U);
}



// Each refusal of CheckDma() returns invalidParameter before anything is written, and the adapter takes the next start once the
// DMA is set right.
void TestRegularDmaRefusalsStartNothingAndStayReady() {
	DmaAdapterG0::Parameters memoryToPeripheral = RegularDataParameters(DmaAdapterG0::DataWidth::B16, false);
	memoryToPeripheral.direction = DmaAdapterG0::Direction::MemoryToPeripheral;

	DmaAdapterG0::Parameters incrementingPeripheral = RegularDataParameters(DmaAdapterG0::DataWidth::B16, false);
	incrementingPeripheral.addressMode = DmaAdapterG0::AddressMode::IncrementingToFixed;

	DmaAdapterG0::Parameters otherRequest = RegularDataParameters(DmaAdapterG0::DataWidth::B16, false);
	otherRequest.peripheral = DmaAdapterG0::Peripheral::Usart1Rx;

	DmaAdapterG0::Parameters byteAt12Bits = RegularDataParameters(DmaAdapterG0::DataWidth::B8, false);

	DmaAdapterG0::Parameters halfwordAt8Bits = RegularDataParameters(DmaAdapterG0::DataWidth::B16, false);

	DmaAdapterG0::Parameters byteAt6BitsLeft = RegularDataParameters(DmaAdapterG0::DataWidth::B8, false);

	EXPECT(RefusedStartLeavesHardwareAlone({ memoryToPeripheral, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right, DmaAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ incrementingPeripheral, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right, DmaAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ otherRequest, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right, DmaAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ byteAt12Bits, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right, DmaAdapterG0::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ halfwordAt8Bits, AdcAdapterG0::Resolution::B8, AdcAdapterG0::DataAlignment::Right, DmaAdapterG0::DataWidth::B8, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ byteAt6BitsLeft, AdcAdapterG0::Resolution::B6, AdcAdapterG0::DataAlignment::Left, DmaAdapterG0::DataWidth::B8, false }));
}



// The G0 has one ADC, so a pointer that is not ADC1 has no DMA request, and the DMA refuses it before anything is started.
void TestRegularDmaRefusesAPointerThatIsNoInstance() {
	ResetCase();
	ADC_TypeDef notAdc;
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(&notAdc, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	int conversions = 0;
	AdcAdapterG0::Irq seenIrq = AdcAdapterG0::Irq::Watchdog;
	adapter.SetOnInterrupt([&](AdcAdapterG0::Irq irqType, uint8) {
		conversions++;
		seenIrq = irqType;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 1);
	dma.IrqHandler();

	EXPECT(conversions == 1);
	EXPECT(seenIrq == AdcAdapterG0::Irq::Conversion);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A DMA transfer error reports Error::Overrun once, and the adapter is ready again.
void TestRegularDmaErrorReportsOverrunOnce() {
	ResetCase();
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

	int errors = 0;
	int conversions = 0;
	AdcAdapterG0::Error seenError = AdcAdapterG0::Error::None;
	adapter.SetOnError([&](AdcAdapterG0::Error errorType) {
		errors++;
		seenError = errorType;
	});
	adapter.SetOnInterrupt([&](AdcAdapterG0::Irq, uint8) {
		conversions++;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	DMA1->ISR |= SimFlagBit(1, 3);
	dma.IrqHandler();

	EXPECT(errors == 1);
	EXPECT(seenError == AdcAdapterG0::Error::Overrun);
	EXPECT(conversions == 0);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// AbortRegular stops the DMA channel and clears the ADC's DMA request, circular or not.
void TestRegularDmaAbortStopsDmaAndClearsRequest() {
	ResetCase();
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	adapter.SetDma(nullptr);
	EXPECT(ConfigureSoftwareGroup(adapter, AdcAdapterG0::ContinuousMode::Single) == ResultStatus::ok);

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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	AdcAdapterG0::RegularParameters parameters;
	parameters.triggerSource = AdcAdapterG0::TriggerSourceOption { 3U };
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
	DmaAdapterG0 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DmaAdapterG0::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG0 adapter(ADC1, AdcAdapterG0::Resolution::B12, AdcAdapterG0::DataAlignment::Right);
	adapter.SetDma(&dma);
	AdcAdapterG0::RegularParameters parameters;
	parameters.triggerSource = AdcAdapterG0::TriggerSourceOption { 3U };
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
