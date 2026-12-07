#define VHAL_STM32_G4_DMA

#include <VHAL.h>
#include <Stm32G4AdcSim.h>
#include <Stm32G4DmaSim.h>
#include <Adapter/Port/STM32/G4/ADCAdapterG4.h>
#include <Adapter/Port/STM32/G4/DMAAdapterG4.h>
#include <cstdint>
#include <cstdio>


// Host tests of the regular-group DMA path of the G4 ADC adapter (RM0440 section 21.4.26, "Managing conversions using the DMA").
// The ADC register model is in shim/Stm32G4AdcSim.h and the DMA model in shim/Stm32G4DmaSim.h. The DMA is set up through its own
// adapter, as a caller does, on channel 1 of DMA1.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDmaG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)


uint32 AddressOf(const void *address) {
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(address));
}


void ResetCase() {
	simAdc1 = ADC_TypeDef();
	simAdc2 = ADC_TypeDef();
	simAdc3 = ADC_TypeDef();
	simAdc4 = ADC_TypeDef();
	simAdc5 = ADC_TypeDef();
	simDma1 = DMA_TypeDef();
	simDma2 = DMA_TypeDef();
	simConversionCompletes = true;
	simStopCompletes = true;
	simStopPollsToFinish = 0;
	simStopPollsLeft = 0;
	simRegularStops = 0;
}



// An adapter with a chosen resolution and data alignment, set as a caller sets them through SetParameters(). The state is read here.
class DmaProbeAdapterG4 : public ADCAdapterG4 {
public:
	DmaProbeAdapterG4(ADC_TypeDef *adc, ADCAdapterG4::Resolution resolutionValue, ADCAdapterG4::DataAlignment alignment): ADCAdapterG4(adc) {
		parameters.resolution = resolutionValue;
		parameters.dataAlignment = alignment;
	}

	ResultStatus State() const {
		return state;
	}
};



// The DMA of the regular data: channel 1 of DMA1, the request of ADC1, peripheral to memory, a fixed peripheral address that
// increments in memory, and the width of one sample.
DMAAdapterG4::Parameters RegularDataParameters(DMAAdapterG4::DataWidth width, bool circular) {
	DMAAdapterG4::Parameters parameters;
	parameters.peripheral = DMAAdapterG4::Peripheral::Adc1;
	parameters.direction = DMAAdapterG4::Direction::PeripheralToMemory;
	parameters.addressMode = DMAAdapterG4::AddressMode::FixedToIncrementing;
	parameters.dataWidth = width;
	parameters.circularMode = circular;
	return parameters;
}



// A software-triggered regular group of one channel.
ResultStatus ConfigureSoftwareGroup(DmaProbeAdapterG4 &adapter) {
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	return adapter.ConfigRegularGroup(parameters, { { 1, 1000 } });
}



// A start the adapter must refuse, with the DMA set to refused and the ADC to the resolution and alignment given.
struct RefusalCase {
	DMAAdapterG4::Parameters refused;
	ADCAdapterG4::Resolution resolution;
	ADCAdapterG4::DataAlignment alignment;
	DMAAdapterG4::DataWidth goodWidth;
	bool readyAfter;
};



// Runs one refused start. The start returns invalidParameter, the DMA channel and the ADC stay off, and no DMA request is set.
// When readyAfter is set, the DMA is then set to goodWidth and the same adapter takes the next start.
bool RefusedStartLeavesHardwareAlone(const RefusalCase &refusal) {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	if (dma.SetParameters(refusal.refused) != ResultStatus::ok) {
		return false;
	}

	DmaProbeAdapterG4 adapter(ADC1, refusal.resolution, refusal.alignment);
	adapter.SetDMA(&dma);
	if (ConfigureSoftwareGroup(adapter) != ResultStatus::ok) {
		return false;
	}

	uint16 buffer[4] = { 0, 0, 0, 0 };
	if (adapter.ReadArrayAsync(buffer, 4) != ResultStatus::invalidParameter) {
		return false;
	}
	if ((DMA1->channels[0].CCR & DMA_CCR_EN) != 0U) {
		return false;
	}
	if ((simAdc1.CR & ADC_CR_ADEN) != 0U) {
		return false;
	}
	if ((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) != 0U) {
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
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(DMA1->channels[0].CPAR == AddressOf(&simAdc1.DR));
	EXPECT(DMA1->channels[0].CMAR == AddressOf(buffer));
	EXPECT(DMA1->channels[0].CNDTR == 4U);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) != 0U);
	EXPECT((simAdc1.CFGR & ADC_CFGR_DMAEN) != 0U);
	EXPECT((simAdc1.IER & ADC_IER_EOCIE) == 0U);
	EXPECT(adapter.State() == ResultStatus::busy);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::busy);
}



// A 6-bit sample is one byte: the count is in bytes, the same as the size.
void TestRegularDmaSixBitStartsOneByteEachSample() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B8, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B6, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(DMA1->channels[0].CPAR == AddressOf(&simAdc1.DR));
	EXPECT(DMA1->channels[0].CMAR == AddressOf(buffer));
	EXPECT(DMA1->channels[0].CNDTR == 4U);
	EXPECT((simAdc1.CFGR & ADC_CFGR_DMAEN) != 0U);
}



// The request mode follows the DMA's circular mode and not the ADC's continuous mode. A normal DMA takes the one-shot request
// (DMAEN only); a circular DMA takes the circular request (DMAEN and DMACFG). RM0440 section 21.4.26.
void TestRegularDmaRequestModeFollowsCircularMode() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);
	uint16 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_LIMITED);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == ADC_CFGR_DMAEN);

	adapter.AbortRegular();
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, true)) == ResultStatus::ok);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(LL_ADC_REG_GetDMATransfer(ADC1) == LL_ADC_REG_DMA_TRANSFER_UNLIMITED);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG));
}



// After a normal DMA read has completed, the ADC's request is off for a synchronous read: DMAEN is clear when the conversion starts,
// because the one-shot DMA froze ADC_DR (RM0440 section 21.4.26). The read does not restore the request afterwards.
void TestSynchronousReadAfterDmaRunsWithRequestOff() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simDma1.ISR |= SimFlag(0, 1);
	dma.IrqHandler();
	EXPECT(adapter.State() == ResultStatus::ready);

	simAdc1.DR = 0x0ABC;
	uint16 sample[1] = { 0 };
	EXPECT(adapter.ReadArray(sample, 1) == ResultStatus::ok);
	EXPECT(simDmaModeAtStart == 0U);
	EXPECT(sample[0] == 0x0ABC);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == 0U);
}



// A continuous ADC keeps ADSTART set after a circular DMA read, since the circular DMA does not end the group (RM0440 section 21.4.26).
// The synchronous read stops that conversion (ADSTP, RM0440 section 21.4.17) before it clears the request, because the hardware ignores a
// write of DMAEN while ADSTART = 1 (RM0440 section 21.7.4). A one-shot transfer complete stops the group itself: see the test of that name.
void TestSynchronousReadAfterContinuousDmaStopsFirst() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	ADCAdapterG4::RegularParameters parameters;
	parameters.continuousMode = ADCAdapterG4::ContinuousMode::Continuous;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { LL_ADC_REG_TRIG_SOFTWARE };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simDma1.ISR |= SimFlag(0, 1);
	dma.IrqHandler();
	EXPECT(adapter.State() == ResultStatus::ready);
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) != 0U);

	simAdc1.DR = 0x0ABC;
	uint16 sample[1] = { 0 };
	EXPECT(adapter.ReadArray(sample, 1) == ResultStatus::ok);
	// One stop for the circular group the read found running, and one at the end of the read, which stops the group it started.
	EXPECT(simRegularStops == 2U);
	EXPECT(simDmaModeAtStart == 0U);
	EXPECT(sample[0] == 0x0ABC);
}



// The interrupt-driven read clears the request too, after a stop of the running conversion (RM0440 sections 21.4.17 and 21.7.4).
void TestInterruptReadClearsRequestAfterDma() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simDma1.ISR |= SimFlag(0, 1);
	dma.IrqHandler();

	adapter.SetDMA(nullptr);
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(simRegularStops == 1U);
	EXPECT(simDmaModeAtStart == 0U);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == 0U);
	EXPECT((simAdc1.IER & ADC_IER_EOCIE) != 0U);
}



// A stop that does not complete within the timeout ends the read with timeout. The DMA request is not written in that case. The stop is
// the one the transfer complete issues (a one-shot transfer ends the group), and it hangs, so the synchronous read finds it pending.
void TestSynchronousReadStopTimesOutAndKeepsRequest() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simStopCompletes = false;
	simDma1.ISR |= SimFlag(0, 1);
	dma.IrqHandler();
	EXPECT((simAdc1.CR & ADC_CR_ADSTP) != 0U);

	adapter.SetTimeout(20);
	uint16 sample[1] = { 0 };
	EXPECT(adapter.ReadArray(sample, 1) == ResultStatus::timeout);
	EXPECT(adapter.State() == ResultStatus::ready);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == ADC_CFGR_DMAEN);
}



// AbortRegular stops the running conversion before it clears the request, so the clear takes effect.
void TestAbortRegularStopsRunningConversionBeforeClearing() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) != 0U);

	adapter.AbortRegular();
	EXPECT(simRegularStops == 1U);
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) == 0U);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == 0U);
}



// A synchronous read stops its group at its end, so the DMA read that follows starts with no group running: the request is set, and the
// only stop is the one the synchronous read made.
void TestDmaReadAfterSynchronousReadSetsRequest() {
	ResetCase();
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);
	uint16 sample[1] = { 0 };
	EXPECT(adapter.ReadArray(sample, 1) == ResultStatus::ok);
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) == 0U);

	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(simDmaModeAtStart == ADC_CFGR_DMAEN);
	EXPECT(simRegularStops == 1U);
}



// Each refusal of CheckDma() returns invalidParameter before anything is written, and the adapter takes the next start once the
// DMA is set right.
void TestRegularDmaRefusalsStartNothingAndStayReady() {
	DMAAdapterG4::Parameters otherInstance = RegularDataParameters(DMAAdapterG4::DataWidth::B16, false);
	otherInstance.peripheral = DMAAdapterG4::Peripheral::Adc2;

	DMAAdapterG4::Parameters memoryToPeripheral = RegularDataParameters(DMAAdapterG4::DataWidth::B16, false);
	memoryToPeripheral.direction = DMAAdapterG4::Direction::MemoryToPeripheral;

	DMAAdapterG4::Parameters incrementingPeripheral = RegularDataParameters(DMAAdapterG4::DataWidth::B16, false);
	incrementingPeripheral.addressMode = DMAAdapterG4::AddressMode::IncrementingToFixed;

	DMAAdapterG4::Parameters byteAt12Bits = RegularDataParameters(DMAAdapterG4::DataWidth::B8, false);

	DMAAdapterG4::Parameters halfwordAt8Bits = RegularDataParameters(DMAAdapterG4::DataWidth::B16, false);

	DMAAdapterG4::Parameters byteAt6BitsLeft = RegularDataParameters(DMAAdapterG4::DataWidth::B8, false);

	EXPECT(RefusedStartLeavesHardwareAlone({ otherInstance, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right, DMAAdapterG4::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ memoryToPeripheral, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right, DMAAdapterG4::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ incrementingPeripheral, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right, DMAAdapterG4::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ byteAt12Bits, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right, DMAAdapterG4::DataWidth::B16, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ halfwordAt8Bits, ADCAdapterG4::Resolution::B8, ADCAdapterG4::DataAlignment::Right, DMAAdapterG4::DataWidth::B8, true }));
	EXPECT(RefusedStartLeavesHardwareAlone({ byteAt6BitsLeft, ADCAdapterG4::Resolution::B6, ADCAdapterG4::DataAlignment::Left, DMAAdapterG4::DataWidth::B8, false }));
}



// A pointer that is no instance of the device has no DMA request, so the DMA refuses it.
void TestRegularDmaRefusesAPointerThatIsNoInstance() {
	ResetCase();
	ADC_TypeDef notAdc;
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(&notAdc, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::invalidParameter);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) == 0U);
	EXPECT((notAdc.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == 0U);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// Starts the regular data of one ADC instance with the DMA request of that instance. The start must be accepted.
bool StartsWithItsRequest(ADC_TypeDef *adc, DMAAdapterG4::DMAPeripheralOption request) {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	DMAAdapterG4::Parameters parameters = RegularDataParameters(DMAAdapterG4::DataWidth::B16, false);
	parameters.peripheral = request;
	if (dma.SetParameters(parameters) != ResultStatus::ok) {
		return false;
	}

	DmaProbeAdapterG4 adapter(adc, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	if (ConfigureSoftwareGroup(adapter) != ResultStatus::ok) {
		return false;
	}

	uint16 buffer[4] = { 0, 0, 0, 0 };
	return adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok;
}



// Each of the five instances takes its own DMAMUX request (RM0440 section 13.3.2, Table 93): ADC1 is 5, ADC2 to ADC5 are 36 to 39.
void TestRegularDmaAcceptsEachInstanceWithItsRequest() {
	EXPECT(StartsWithItsRequest(ADC1, DMAAdapterG4::Peripheral::Adc1));
	EXPECT(StartsWithItsRequest(ADC2, DMAAdapterG4::Peripheral::Adc2));
	EXPECT(StartsWithItsRequest(ADC3, DMAAdapterG4::Peripheral::Adc3));
	EXPECT(StartsWithItsRequest(ADC4, DMAAdapterG4::Peripheral::Adc4));
	EXPECT(StartsWithItsRequest(ADC5, DMAAdapterG4::Peripheral::Adc5));
}



// The transfer-complete interrupt of the DMA gives one Irq::Conversion, and the adapter is ready again.
void TestRegularDmaTransferCompleteGivesOneConversion() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	int conversions = 0;
	ADCAdapterG4::Irq seenIrq = ADCAdapterG4::Irq::Watchdog;
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq irqType, uint8) {
		conversions++;
		seenIrq = irqType;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simDma1.ISR |= SimFlag(0, 1);
	dma.IrqHandler();

	EXPECT(conversions == 1);
	EXPECT(seenIrq == ADCAdapterG4::Irq::Conversion);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A DMA transfer error reports Error::Overrun once, and the adapter is ready again.
void TestRegularDmaErrorReportsOverrunOnce() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	int errors = 0;
	int conversions = 0;
	ADCAdapterG4::Error seenError = ADCAdapterG4::Error::None;
	adapter.SetOnError([&](ADCAdapterG4::Error errorType) {
		errors++;
		seenError = errorType;
	});
	adapter.SetOnInterrupt([&](ADCAdapterG4::Irq, uint8) {
		conversions++;
	});

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simDma1.ISR |= SimFlag(0, 3);
	dma.IrqHandler();

	EXPECT(errors == 1);
	EXPECT(seenError == ADCAdapterG4::Error::Overrun);
	EXPECT(conversions == 0);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// AbortRegular stops the DMA channel and clears the ADC's DMA request.
void TestRegularDmaAbortStopsDmaAndClearsRequest() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) != 0U);

	adapter.AbortRegular();
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) == 0U);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == 0U);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// With no DMA set, the regular read is the interrupt path: the end-of-conversion interrupt is enabled and no DMA request is set.
void TestRegularWithoutDmaKeepsInterruptPath() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	adapter.SetDMA(nullptr);
	EXPECT(ConfigureSoftwareGroup(adapter) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_EN) == 0U);
	EXPECT((simAdc1.CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) == 0U);
	EXPECT((simAdc1.IER & ADC_IER_EOCIE) != 0U);
}


// A normal DMA read on a hardware trigger: its transfer complete stops the group (ADSTP, RM0440 section 21.4.17), so ADSTART is clear when
// the transfer is over. The stop is issued from the interrupt and does not wait.
void TestRegularDmaTransferCompleteStopsHardwareTriggeredGroup() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, false)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) != 0U);

	simDma1.ISR |= SimFlag(0, 1);
	dma.IrqHandler();
	EXPECT((simAdc1.CR & ADC_CR_ADSTART) == 0U);
	EXPECT((simAdc1.CR & ADC_CR_ADSTP) == 0U);
	EXPECT(simRegularStops == 1U);
	EXPECT(adapter.State() == ResultStatus::ready);
}



// A circular DMA read on a hardware trigger keeps its group running after the transfer complete, until AbortRegular (the circular
// DMA never ends, so the group is not stopped there).
void TestRegularCircularDmaTransferCompleteKeepsGroupRunning() {
	ResetCase();
	DMAAdapterG4 dma(DMA1, 1);
	EXPECT(dma.SetParameters(RegularDataParameters(DMAAdapterG4::DataWidth::B16, true)) == ResultStatus::ok);
	DmaProbeAdapterG4 adapter(ADC1, ADCAdapterG4::Resolution::B12, ADCAdapterG4::DataAlignment::Right);
	adapter.SetDMA(&dma);
	ADCAdapterG4::RegularParameters parameters;
	parameters.triggerSource = ADCAdapterG4::TriggerSourceOption { 3U };
	EXPECT(adapter.ConfigRegularGroup(parameters, { { 1, 1000 } }) == ResultStatus::ok);

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	simDma1.ISR |= SimFlag(0, 1);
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
	TestSynchronousReadAfterContinuousDmaStopsFirst();
	TestInterruptReadClearsRequestAfterDma();
	TestSynchronousReadStopTimesOutAndKeepsRequest();
	TestAbortRegularStopsRunningConversionBeforeClearing();
	TestDmaReadAfterSynchronousReadSetsRequest();
	TestRegularDmaRefusalsStartNothingAndStayReady();
	TestRegularDmaRefusesAPointerThatIsNoInstance();
	TestRegularDmaAcceptsEachInstanceWithItsRequest();
	TestRegularDmaTransferCompleteGivesOneConversion();
	TestRegularDmaErrorReportsOverrunOnce();
	TestRegularDmaAbortStopsDmaAndClearsRequest();
	TestRegularWithoutDmaKeepsInterruptPath();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G4 ADC DMA checks passed\n");
	return 0;
}
