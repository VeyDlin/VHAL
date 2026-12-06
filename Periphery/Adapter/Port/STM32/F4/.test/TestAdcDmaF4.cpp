#define VHAL_STM32_F4_DMA

#include <VHAL.h>
#include <Stm32F4AdcSim.h>
#include <Stm32F4DmaSim.h>
#include <Adapter/Port/STM32/F4/ADCAdapterF4.h>
#include <Adapter/Port/STM32/F4/DMAAdapterF4.h>
#include <cstdint>
#include <cstdio>


// Host tests of the F4 ADC regular-group DMA: the instance and stream a request is accepted on, the transfer the DMA starts,
// the DDS bit that follows the DMA's circular mode (RM0090 sections 13.8.1 and 13.13.3, RM0383 sections 11.8.1 and 11.12.3), the
// refusals, the transfer-complete and error handlers, and the abort. The register models are in shim/Stm32F4AdcSim.h and
// shim/Stm32F4DmaSim.h.


namespace {


using AdcResolution = ADCAdapterF4::Resolution;
using AdcAlignment = ADCAdapterF4::DataAlignment;


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDmaF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestAdcDmaF4.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	simConversionCompletes = true;
	simAdc1 = ADC_TypeDef();
	simAdc2 = ADC_TypeDef();
	simAdc3 = ADC_TypeDef();
	simDma1 = DMA_TypeDef();
	simDma2 = DMA_TypeDef();
}


// True when no stream of either controller is enabled.
bool NoStreamEnabled() {
	for (uint32 stream = 0; stream < 8; stream++) {
		if (SimDmaStreamEnabled(DMA1, stream) || SimDmaStreamEnabled(DMA2, stream)) {
			return false;
		}
	}
	return true;
}


// The address the adapter writes to a DMA register: the low 32 bits of the pointer, as the register takes them.
uint32 AddressOf(const void *address) {
	return static_cast<uint32>(reinterpret_cast<uintptr_t>(address));
}


// The parameters of a stream that serves an ADC: peripheral to memory, the peripheral address fixed, the request and the item
// width of the case, and the circular mode of the case.
ADMA::Parameters AdcParameters(ADMA::DMAPeripheralOption request, ADMA::DataWidth width, bool circular) {
	ADMA::Parameters params;
	params.peripheral = request;
	params.direction = ADMA::Direction::PeripheralToMemory;
	params.addressMode = ADMA::AddressMode::FixedToIncrementing;
	params.circularMode = circular;
	params.dataWidth = width;
	return params;
}


// The adapter on an instance, with the resolution and alignment of the case.
class CaseAdapter : public ADCAdapterF4 {
public:
	CaseAdapter(ADC_TypeDef *adc, AdcResolution resolutionValue, AdcAlignment alignment): ADCAdapterF4(adc) {
		parameters.resolution = resolutionValue;
		parameters.dataAlignment = alignment;
	}
};


// A read of four bytes through a stream the adapter must refuse. It returns invalidParameter, no stream is enabled and the ADC's
// DMA bit stays clear.
bool ReadRefused(CaseAdapter &adapter, ADC_TypeDef *adc, ADMA &refused) {
	uint8 buffer[4] = { 0, 0, 0, 0 };
	adapter.SetDMA(&refused);

	bool refusedWithStatus = adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::invalidParameter;
	bool nothingStarted = NoStreamEnabled() && (adc->CR2 & ADC_CR2_DMA) == 0;
	return refusedWithStatus && nothingStarted;
}


// A read of four bytes through a valid stream. It is ok, which shows the adapter was left ready by the refusal before it.
bool ReadOk(CaseAdapter &adapter, ADMA &valid) {
	uint8 buffer[4] = { 0, 0, 0, 0 };
	adapter.SetDMA(&valid);

	return adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok;
}



// ADC1 on DMA2 stream 0, request channel 0, 12 bits: the DMA reads the data register into the buffer, the count is in bytes
// (two halfwords here), and the ADC's DMA request and overrun interrupt are on. The end-of-conversion interrupt stays off.
void TestReadStartsDmaFromDataRegisterIntoBuffer() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);

	EXPECT(SimDmaStreamEnabled(DMA2, 0));
	EXPECT_EQ(simDma2.PAR[0], AddressOf(&simAdc1.DR));
	EXPECT_EQ(simDma2.M0AR[0], AddressOf(buffer));
	EXPECT_EQ(simDma2.NDTR[0], 2);
	EXPECT_EQ(simDma2.CR[0] & DMA_SxCR_CHSEL, LL_DMA_CHANNEL_0);
	EXPECT_EQ(simDma2.CR[0] & DMA_SxCR_DIR, LL_DMA_DIRECTION_PERIPH_TO_MEMORY);
	EXPECT((simAdc1.CR2 & ADC_CR2_DMA) != 0);
	EXPECT((simAdc1.CR1 & ADC_CR1_OVRIE) != 0);
	EXPECT((simAdc1.CR1 & ADC_CR1_EOCIE) == 0);
}



// Eight-bit results are one byte each, so the DMA moves bytes: three results give a count of three.
void TestEightBitResultsMoveOneByteEach() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B8, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B8, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[3] = { 0, 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 3) == ResultStatus::ok);
	EXPECT_EQ(simDma2.NDTR[0], 3);
	EXPECT_EQ(simDma2.CR[0] & DMA_SxCR_PSIZE, LL_DMA_PDATAALIGN_BYTE);
}



// Six, ten and twelve-bit results, and twelve-bit left-aligned results, are one item per sample and are accepted.
void TestAcceptsOneItemPerSampleAtEachResolution() {
	ResetCase();
	CaseAdapter sixBit(ADC1, AdcResolution::B6, AdcAlignment::Right);
	ADMA sixBitDma(DMA2, 0);
	EXPECT(sixBitDma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B8, false)) == ResultStatus::ok);
	EXPECT(ReadOk(sixBit, sixBitDma));

	ResetCase();
	CaseAdapter tenBit(ADC1, AdcResolution::B10, AdcAlignment::Right);
	ADMA tenBitDma(DMA2, 0);
	EXPECT(tenBitDma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(ReadOk(tenBit, tenBitDma));

	ResetCase();
	CaseAdapter twelveBitLeft(ADC1, AdcResolution::B12, AdcAlignment::Left);
	ADMA twelveBitLeftDma(DMA2, 0);
	EXPECT(twelveBitLeftDma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	EXPECT(ReadOk(twelveBitLeft, twelveBitLeftDma));
}



// A normal DMA (circularMode off) runs the ADC with DDS cleared, so no request follows its last transfer (RM0090 13.13.3, DDS).
// DMA is set for the start. The stream runs in normal mode.
void TestNormalDmaClearsDdsAndSetsDmaBit() {
	ResetCase();
	simAdc1.CR2 = ADC_CR2_DDS;
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_DDS) == 0);
	EXPECT((simAdc1.CR2 & ADC_CR2_DMA) != 0);
	EXPECT((simDma2.CR[0] & DMA_SxCR_CIRC) == 0);
}



// A circular DMA sets DDS, so the ADC keeps requesting after each pass of the buffer (RM0090 13.13.3, DDS). The stream runs in
// circular mode.
void TestCircularDmaSetsDds() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, true)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_DDS) != 0);
	EXPECT((simAdc1.CR2 & ADC_CR2_DMA) != 0);
	EXPECT((simDma2.CR[0] & DMA_SxCR_CIRC) != 0);
}



// ADC1 is also served by stream 4 on channel 0 (RM0090 Table 44, RM0383 Table 28).
void TestAdcOneIsAcceptedOnStreamFour() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 4);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT(SimDmaStreamEnabled(DMA2, 4));
	EXPECT_EQ(simDma2.PAR[4], AddressOf(&simAdc1.DR));
	EXPECT_EQ(simDma2.CR[4] & DMA_SxCR_CHSEL, LL_DMA_CHANNEL_0);
}



// ADC2 is served by streams 2 and 3 on channel 1 (RM0090 Table 44). Stream 3 is accepted.
void TestAdcTwoIsAcceptedOnStreamThreeChannelOne() {
	ResetCase();
	CaseAdapter adapter(ADC2, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 3);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel1, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT(SimDmaStreamEnabled(DMA2, 3));
	EXPECT_EQ(simDma2.PAR[3], AddressOf(&simAdc2.DR));
	EXPECT_EQ(simDma2.CR[3] & DMA_SxCR_CHSEL, LL_DMA_CHANNEL_1);
}



// ADC2 on stream 1 is refused: no stream of ADC2 is stream 1, and nothing is started.
void TestAdcTwoRefusesStreamOne() {
	ResetCase();
	CaseAdapter adapter(ADC2, AdcResolution::B12, AdcAlignment::Right);
	ADMA refused(DMA2, 1);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel1, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	ADMA valid(DMA2, 2);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel1, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC2, refused));
	EXPECT(ReadOk(adapter, valid));
}



// ADC3 is served by streams 0 and 1 on channel 2 (RM0090 Table 44). Stream 1 is accepted.
void TestAdcThreeIsAcceptedOnStreamOneChannelTwo() {
	ResetCase();
	CaseAdapter adapter(ADC3, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 1);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel2, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT(SimDmaStreamEnabled(DMA2, 1));
	EXPECT_EQ(simDma2.PAR[1], AddressOf(&simAdc3.DR));
	EXPECT_EQ(simDma2.CR[1] & DMA_SxCR_CHSEL, LL_DMA_CHANNEL_2);
}



// ADC3 on channel 0 of stream 0 is refused: stream 0 carries ADC3 on channel 2, and channel 0 there is ADC1's request.
void TestAdcThreeRefusesChannelZeroOnStreamZero() {
	ResetCase();
	CaseAdapter adapter(ADC3, AdcResolution::B12, AdcAlignment::Right);
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel2, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC3, refused));
	EXPECT(ReadOk(adapter, valid));
}



// Stream 1 is not a stream of ADC1, so a stream that carries another peripheral is refused. Nothing is started.
void TestRefusesStreamThatDoesNotServeAdcOne() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA refused(DMA2, 1);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
	EXPECT(ReadOk(adapter, valid));
}



// DMA1 does not serve any ADC on the F4, so a stream of DMA1 is refused even on stream 0.
void TestRefusesDmaOneController() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA refused(DMA1, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
	EXPECT(ReadOk(adapter, valid));
}



// Stream 0 carries ADC1 on channel 0, so another request on the same stream is refused.
void TestRefusesOtherRequestOnStreamZero() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel1, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
	EXPECT(ReadOk(adapter, valid));
}



// A memory-to-peripheral stream is refused: the ADC's data moves from the peripheral to memory.
void TestRefusesMemoryToPeripheralDirection() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA::Parameters params = AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false);
	params.direction = ADMA::Direction::MemoryToPeripheral;
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(params) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
	EXPECT(ReadOk(adapter, valid));
}



// A stream that increments the peripheral address is refused: the data register stays at one address.
void TestRefusesIncrementingPeripheralAddress() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA::Parameters params = AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false);
	params.addressMode = ADMA::AddressMode::IncrementingToIncrementing;
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(params) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
	EXPECT(ReadOk(adapter, valid));
}



// A byte stream is refused at 12 bits: a 12-bit result is a halfword.
void TestRefusesByteItemsAtTwelveBits() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B8, false)) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
	EXPECT(ReadOk(adapter, valid));
}



// A halfword stream is refused at 8 bits: an 8-bit result is a byte.
void TestRefusesHalfwordItemsAtEightBits() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B8, AdcAlignment::Right);
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	ADMA valid(DMA2, 0);
	EXPECT(valid.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B8, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
	EXPECT(ReadOk(adapter, valid));
}



// Eight-bit results left-aligned are refused: a byte read of the left-aligned register takes the wrong bits. Nothing is started.
void TestRefusesLeftAlignedEightBitResults() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B8, AdcAlignment::Left);
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B8, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
}



// Six-bit results left-aligned are refused for the same reason.
void TestRefusesLeftAlignedSixBitResults() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B6, AdcAlignment::Left);
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B8, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, ADC1, refused));
}



// An ADC handle that is none of ADC1 to ADC3 has no stream in the request table, so a DMA is refused and nothing is started.
void TestRefusesInstanceWithoutDmaStream() {
	ResetCase();
	ADC_TypeDef unknown;
	CaseAdapter adapter(&unknown, AdcResolution::B12, AdcAlignment::Right);
	ADMA refused(DMA2, 0);
	EXPECT(refused.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);

	EXPECT(ReadRefused(adapter, &unknown, refused));
}



// The end of a normal transfer: the stream has stopped and its transfer-complete flag is up. The adapter gives one conversion
// interrupt and is ready. The overrun interrupt is turned off, since no request follows the last transfer of a normal DMA.
void TestNormalTransferCompleteRaisesConversionOnceAndTurnsOverrunOff() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);

	int conversionCalls = 0;
	ADCAdapterF4::Irq seenIrq = ADCAdapterF4::Irq::Injected;
	adapter.SetOnInterrupt([&](ADCAdapterF4::Irq irqType, uint8) {
		conversionCalls++;
		seenIrq = irqType;
	});

	simDma2.LISR |= 1U << 5;
	simDma2.CR[0] &= ~DMA_SxCR_EN;
	dma.IrqHandler();

	EXPECT(conversionCalls == 1);
	EXPECT(seenIrq == ADCAdapterF4::Irq::Conversion);
	EXPECT((simAdc1.CR1 & ADC_CR1_OVRIE) == 0);
	EXPECT(ReadOk(adapter, dma));
}



// A circular transfer never ends, so the overrun interrupt stays on for the buffer that the application has to keep up with.
void TestCircularTransferCompleteKeepsOverrunInterrupt() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, true)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);

	int conversionCalls = 0;
	adapter.SetOnInterrupt([&](ADCAdapterF4::Irq, uint8) {
		conversionCalls++;
	});

	simDma2.LISR |= 1U << 5;
	dma.IrqHandler();

	EXPECT(conversionCalls == 1);
	EXPECT((simAdc1.CR1 & ADC_CR1_OVRIE) != 0);
}



// A transfer error of the stream ends the run: the adapter reports Overrun, gives no conversion interrupt, and is ready.
void TestTransferErrorReportsOverrunAndReady() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);

	int errorCalls = 0;
	int conversionCalls = 0;
	ADCAdapterF4::Error seenError = ADCAdapterF4::Error::None;
	adapter.SetOnError([&](ADCAdapterF4::Error errorType) {
		errorCalls++;
		seenError = errorType;
	});
	adapter.SetOnInterrupt([&](ADCAdapterF4::Irq, uint8) {
		conversionCalls++;
	});

	simDma2.LISR |= 1U << 3;
	dma.IrqHandler();

	EXPECT(errorCalls == 1);
	EXPECT(seenError == ADCAdapterF4::Error::Overrun);
	EXPECT(conversionCalls == 0);
	EXPECT(ReadOk(adapter, dma));
}



// AbortRegular stops the DMA and clears the ADC's DMA enable, and the overrun interrupt that the read enabled.
void TestAbortRegularStopsDmaAndClearsDmaBit() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT(SimDmaStreamEnabled(DMA2, 0));

	adapter.AbortRegular();

	EXPECT(!SimDmaStreamEnabled(DMA2, 0));
	EXPECT((simAdc1.CR2 & ADC_CR2_DMA) == 0);
	EXPECT((simAdc1.CR1 & ADC_CR1_OVRIE) == 0);
}


// The external trigger is armed with the DMA (RM0383 11.6, EXTEN). A normal transfer that completes clears EXTEN with the DMA's
// request, so no later event converts for a read that has ended.
void TestExternalTriggerArmsWithDmaAndNormalCompletionDisarms() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	ADCAdapterF4::RegularParameters regular;
	regular.triggerSource = ADCAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 1, 1000 } }) == ResultStatus::ok);

	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT(SimDmaStreamEnabled(DMA2, 0));
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);

	simDma2.LISR |= 1U << 5;
	simDma2.CR[0] &= ~DMA_SxCR_EN;
	dma.IrqHandler();

	EXPECT((simAdc1.CR2 & ADC_CR2_EXTEN) == 0U);
}


// A circular transfer never ends, so EXTEN stays armed with the DMA until AbortRegular.
void TestExternalTriggerCircularCompletionKeepsEnableUntilAbort() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, true)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	ADCAdapterF4::RegularParameters regular;
	regular.triggerSource = ADCAdapterF4::TriggerSource::Timer1Channel1;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 1, 1000 } }) == ResultStatus::ok);

	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	simDma2.LISR |= 1U << 5;
	dma.IrqHandler();
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);

	adapter.AbortRegular();
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTEN) == 0U);
}


// A normal transfer ends the read whatever the continuous mode, so it disarms EXTEN in continuous mode too.
void TestNormalDmaCompletionDisarmsInContinuousMode() {
	ResetCase();
	CaseAdapter adapter(ADC1, AdcResolution::B12, AdcAlignment::Right);
	ADMA dma(DMA2, 0);
	EXPECT(dma.SetParameters(AdcParameters(ADMA::Peripheral::Channel0, ADMA::DataWidth::B16, false)) == ResultStatus::ok);
	adapter.SetDMA(&dma);
	ADCAdapterF4::RegularParameters regular;
	regular.triggerSource = ADCAdapterF4::TriggerSource::Timer1Channel1;
	regular.continuousMode = ADCAdapterF4::ContinuousMode::Continuous;
	EXPECT(adapter.ConfigRegularGroup(regular, { { 1, 1000 } }) == ResultStatus::ok);

	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 4) == ResultStatus::ok);
	EXPECT((simAdc1.CR2 & ADC_CR2_EXTEN) == LL_ADC_REG_TRIG_EXT_RISING);

	simDma2.LISR |= 1U << 5;
	simDma2.CR[0] &= ~DMA_SxCR_EN;
	dma.IrqHandler();

	EXPECT((simAdc1.CR2 & ADC_CR2_EXTEN) == 0U);
}


} // namespace


int main() {
	TestNormalDmaCompletionDisarmsInContinuousMode();
	TestExternalTriggerArmsWithDmaAndNormalCompletionDisarms();
	TestExternalTriggerCircularCompletionKeepsEnableUntilAbort();
	TestReadStartsDmaFromDataRegisterIntoBuffer();
	TestEightBitResultsMoveOneByteEach();
	TestAcceptsOneItemPerSampleAtEachResolution();
	TestNormalDmaClearsDdsAndSetsDmaBit();
	TestCircularDmaSetsDds();
	TestAdcOneIsAcceptedOnStreamFour();
	TestAdcTwoIsAcceptedOnStreamThreeChannelOne();
	TestAdcTwoRefusesStreamOne();
	TestAdcThreeIsAcceptedOnStreamOneChannelTwo();
	TestAdcThreeRefusesChannelZeroOnStreamZero();
	TestRefusesStreamThatDoesNotServeAdcOne();
	TestRefusesDmaOneController();
	TestRefusesOtherRequestOnStreamZero();
	TestRefusesMemoryToPeripheralDirection();
	TestRefusesIncrementingPeripheralAddress();
	TestRefusesByteItemsAtTwelveBits();
	TestRefusesHalfwordItemsAtEightBits();
	TestRefusesLeftAlignedEightBitResults();
	TestRefusesLeftAlignedSixBitResults();
	TestRefusesInstanceWithoutDmaStream();
	TestNormalTransferCompleteRaisesConversionOnceAndTurnsOverrunOff();
	TestCircularTransferCompleteKeepsOverrunInterrupt();
	TestTransferErrorReportsOverrunAndReady();
	TestAbortRegularStopsDmaAndClearsDmaBit();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all ADC DMA checks passed\n");
	return 0;
}
