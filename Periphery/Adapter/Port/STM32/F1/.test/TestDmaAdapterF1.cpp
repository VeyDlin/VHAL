#include <VHAL.h>
#include <Stm32F1DmaSim.h>
#include <Adapter/Port/STM32/F1/DMAAdapterF1.h>
#include <cstdio>


// Host tests of the F1 DMA adapter on the channel register model. They check the request routing of RM0008 Tables 78 and 79,
// the clock and busy refusals, the programmed registers, the size in items, the status latch and the interrupt flags. The
// interrupt flags are raised by the test as the hardware would raise them, and IFCR clears them as the model does.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDmaAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// Both controllers from reset, with both clocks on.
void ResetWithClocks() {
	SimResetDma(DMA1);
	SimResetDma(DMA2);
	simAhbEnabled = LL_AHB1_GRP1_PERIPH_DMA1 | LL_AHB1_GRP1_PERIPH_DMA2;
}


// A transmit of bytes from memory to a peripheral request, with the address and width the tests use.
DMAAdapterF1::Parameters TxParameters(DMAAdapterF1::DMAPeripheralOption request) {
	DMAAdapterF1::Parameters parameters;
	parameters.peripheral = request;
	parameters.direction = DMAAdapterF1::Direction::MemoryToPeripheral;
	parameters.addressMode = DMAAdapterF1::AddressMode::IncrementingToFixed;
	parameters.dataWidth = DMAAdapterF1::DataWidth::B8;
	return parameters;
}


uint8 txBuffer[64] {};
uint8 rxBuffer[64] {};
uint8 bigBuffer[65537] {};


void TestChannelRangeIsRefusedWithoutWrites() {
	ResetWithClocks();

	DMAAdapterF1 zero(DMA1, 0);
	DMAAdapterF1 eight(DMA1, 8);
	DMAAdapterF1 dma2Six(DMA2, 6);
	DMAAdapterF1 dma2Five(DMA2, 5);

	EXPECT(zero.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::invalidParameter);
	EXPECT(eight.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::invalidParameter);
	EXPECT(dma2Six.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Adc3)) == ResultStatus::invalidParameter);
	EXPECT(simProtectedWrites == 0);
	EXPECT(DMA1->channels[0].CCR == 0);
	EXPECT(DMA2->channels[4].CCR == 0);

	EXPECT(dma2Five.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Adc3)) == ResultStatus::ok);
}


void TestClockOffIsNotReadyWithoutWrites() {
	ResetWithClocks();
	simAhbEnabled = 0;

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::notReady);
	EXPECT(DMA1->channels[3].CCR == 0);
	EXPECT(DMA1->channels[3].CPAR == 0);
}


void TestRequestOnAnotherChannelIsRefused() {
	ResetWithClocks();

	// USART1_TX is wired to DMA1 channel 4 only.
	DMAAdapterF1 wrongChannel(DMA1, 3);
	EXPECT(wrongChannel.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::invalidParameter);

	// A DMA2 request on a DMA1 channel, and a DMA1 request on a DMA2 channel, are refused as well.
	DMAAdapterF1 dma1One(DMA1, 1);
	EXPECT(dma1One.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Spi3Rx)) == ResultStatus::invalidParameter);
	DMAAdapterF1 dma2Five(DMA2, 5);
	EXPECT(dma2Five.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::invalidParameter);

	// No request at all (the default code) is refused.
	DMAAdapterF1 noRequest(DMA1, 4);
	EXPECT(noRequest.SetParameters(TxParameters(DMAAdapterF1::DMAPeripheralOption { 0 })) == ResultStatus::invalidParameter);

	EXPECT(simProtectedWrites == 0);
	EXPECT(DMA1->channels[2].CCR == 0);
	EXPECT(DMA1->channels[0].CCR == 0);
}


void TestRequestOnItsChannelIsAccepted() {
	ResetWithClocks();

	DMAAdapterF1 usart(DMA1, 4);
	EXPECT(usart.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(usart.IsChannel(DMA1, 4));
	EXPECT(!usart.IsChannel(DMA1, 5));
	EXPECT(!usart.IsChannel(DMA2, 4));

	// TIM1 has four requests on channel 4 of DMA1 (RM0008 Table 78), and any of them is accepted there.
	DMAAdapterF1 tim(DMA1, 4);
	EXPECT(tim.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Tim1Com)) == ResultStatus::ok);

	// Channel 1 of DMA1 serves the ADC and TIM2_CH3, and channel 3 of DMA2 serves TIM6_UP and the DAC requests.
	DMAAdapterF1 adc(DMA1, 1);
	EXPECT(adc.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Adc1)) == ResultStatus::ok);
	DMAAdapterF1 tim6(DMA2, 3);
	EXPECT(tim6.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Tim6Up)) == ResultStatus::ok);
}


void TestMemoryToMemoryRunsOnAnyChannelButNotCircular() {
	ResetWithClocks();

	DMAAdapterF1::Parameters parameters;
	parameters.direction = DMAAdapterF1::Direction::MemoryToMemory;
	parameters.addressMode = DMAAdapterF1::AddressMode::IncrementingToIncrementing;
	parameters.dataWidth = DMAAdapterF1::DataWidth::B8;

	DMAAdapterF1 dma(DMA1, 1);
	EXPECT(dma.SetParameters(parameters) == ResultStatus::ok);
	EXPECT((DMA1->channels[0].CCR & DMA_CCR_MEM2MEM) != 0);

	parameters.circularMode = true;
	DMAAdapterF1 circular(DMA1, 2);
	EXPECT(circular.SetParameters(parameters) == ResultStatus::notSupported);
	EXPECT(DMA1->channels[1].CCR == 0);
}


void TestWidthMismatchAndBadPriorityAreRefused() {
	ResetWithClocks();

	DMAAdapterF1::Parameters parameters = TxParameters(DMAAdapterF1::Peripheral::Usart1Tx);
	parameters.periphDataWidth = DMAAdapterF1::DataWidth::B16;

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(parameters) == ResultStatus::invalidParameter);

	DMAAdapterF1::Parameters priority = TxParameters(DMAAdapterF1::Peripheral::Usart1Tx);
	priority.priority = 4;
	EXPECT(dma.SetParameters(priority) == ResultStatus::invalidParameter);
	EXPECT(simProtectedWrites == 0);
	EXPECT(DMA1->channels[3].CCR == 0);
}


void TestStartProgramsTheChannelAndEnablesIt() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);

	const DMA_Channel_TypeDef &channel = DMA1->channels[3];
	EXPECT(channel.CMAR == static_cast<uint32>(reinterpret_cast<uintptr_t>(txBuffer)));
	EXPECT(channel.CPAR == static_cast<uint32>(reinterpret_cast<uintptr_t>(rxBuffer)));
	EXPECT(channel.CNDTR == 8);
	EXPECT((channel.CCR & DMA_CCR_DIR) != 0);
	EXPECT((channel.CCR & DMA_CCR_EN) != 0);
	EXPECT((channel.CCR & DMA_CCR_TEIE) != 0);
	EXPECT((channel.CCR & DMA_CCR_TCIE) != 0);
	EXPECT((channel.CCR & DMA_CCR_HTIE) == 0);
	EXPECT((channel.CCR & DMA_CCR_CIRC) == 0);
	EXPECT(dma.GetLastTransferSize() == 8);
	EXPECT(!dma.IsRunCircular());
	EXPECT(dma.GetStatus() == ResultStatus::busy);
}


// A 16-bit channel has half-word items on both sides: PSIZE and MSIZE both take the half-word code (RM0008 13.4.3, CCR).
void TestSixteenBitItemsSetPeripheralAndMemorySizes() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	DMAAdapterF1::Parameters parameters;
	parameters.peripheral = DMAAdapterF1::Peripheral::Usart1Tx;
	parameters.direction = DMAAdapterF1::Direction::MemoryToPeripheral;
	parameters.dataWidth = DMAAdapterF1::DataWidth::B16;
	parameters.periphDataWidth = DMAAdapterF1::DataWidth::B16;
	EXPECT(dma.SetParameters(parameters) == ResultStatus::ok);

	const DMA_Channel_TypeDef &channel = DMA1->channels[3];
	EXPECT((channel.CCR & DMA_CCR_PSIZE) == DMA_CCR_PSIZE_0);
	EXPECT((channel.CCR & DMA_CCR_MSIZE) == DMA_CCR_MSIZE_0);
}


void TestPeripheralSideIsTheDestinationForTransmit() {
	ResetWithClocks();

	// Transmit with a fixed memory address and an incrementing peripheral address, which the adapter maps to PINC.
	DMAAdapterF1::Parameters parameters = TxParameters(DMAAdapterF1::Peripheral::Usart1Tx);
	parameters.addressMode = DMAAdapterF1::AddressMode::FixedToIncrementing;

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(parameters) == ResultStatus::ok);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_PINC) != 0);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_MINC) == 0);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_PL) == 0);

	parameters.priority = 2;
	EXPECT(dma.SetParameters(parameters) == ResultStatus::ok);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_PL) == DMA_CCR_PL_1);
}


void TestSizeIsCountedInItemsAndBadSizesAreRefused() {
	ResetWithClocks();

	DMAAdapterF1::Parameters parameters = TxParameters(DMAAdapterF1::Peripheral::Usart1Tx);
	parameters.dataWidth = DMAAdapterF1::DataWidth::B16;
	parameters.periphDataWidth = DMAAdapterF1::DataWidth::B16;

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(parameters) == ResultStatus::ok);

	// Three halfwords are six bytes: the counter holds three items.
	EXPECT(dma.Start(reinterpret_cast<uint16*>(txBuffer), reinterpret_cast<uint16*>(rxBuffer), 3) == ResultStatus::ok);
	EXPECT(DMA1->channels[3].CNDTR == 3);
	EXPECT(dma.GetLastTransferSize() == 3);
	dma.Stop();

	// Zero items and an odd byte count are refused before the channel is touched.
	EXPECT(dma.Start(reinterpret_cast<uint16*>(txBuffer), reinterpret_cast<uint16*>(rxBuffer), 0) == ResultStatus::invalidParameter);
	EXPECT(dma.Start(txBuffer, rxBuffer, 3) == ResultStatus::invalidParameter);
}


void TestCountLimitIsSixtyFiveThousandItems() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(bigBuffer, rxBuffer, 65536) == ResultStatus::invalidParameter);
	EXPECT(DMA1->channels[3].CNDTR == 0);

	EXPECT(dma.Start(bigBuffer, rxBuffer, 65535) == ResultStatus::ok);
	EXPECT(DMA1->channels[3].CNDTR == 65535);
}


void TestBusyWhileEnabledLeavesTheChannelAlone() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);

	EXPECT(dma.Start(txBuffer, rxBuffer, 4) == ResultStatus::busy);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::busy);
	EXPECT(DMA1->channels[3].CNDTR == 8);
	EXPECT(simProtectedWrites == 0);
}


void TestStopAbortsTheRunAndSilencesItsInterrupts() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	int completeCount = 0;
	dma.onTransferComplete = [&completeCount]() { completeCount++; };

	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT(dma.Stop() == ResultStatus::ok);

	EXPECT((DMA1->channels[3].CCR & DMA_CCR_EN) == 0);
	EXPECT(dma.GetStatus() == ResultStatus::stop);

	// The channel drains a completion after the stop: no callback, and the flag is cleared.
	SimRaiseFlag(DMA1, 4, 1);
	dma.IrqHandler();
	EXPECT(completeCount == 0);
	EXPECT((DMA1->ISR & SimFlagBit(4, 1)) == 0);
}


void TestIdleAdapterReportsStop() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.GetStatus() == ResultStatus::stop);
}


void TestCompletionCallsBackAndLatchesOk() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	int completeCount = 0;
	dma.onTransferComplete = [&completeCount]() { completeCount++; };

	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);

	SimCompleteNormal(DMA1, 4);
	dma.IrqHandler();

	EXPECT(completeCount == 1);
	EXPECT(dma.GetStatus() == ResultStatus::ok);
	EXPECT((DMA1->ISR & SimFlagBit(4, 1)) == 0);
	EXPECT(DMA1->IFCR.last == SimFlagBit(4, 1));
	EXPECT(simGlobalFlagClears == 0);
}


void TestCompletionWithoutItsInterruptStillLatchesOk() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	int completeCount = 0;
	dma.onTransferComplete = [&completeCount]() { completeCount++; };
	DMAAdapterF1::Parameters parameters = TxParameters(DMAAdapterF1::Peripheral::Usart1Tx);
	parameters.enableTransferCompleteIT = false;

	EXPECT(dma.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_TCIE) == 0);

	SimCompleteNormal(DMA1, 4);
	dma.IrqHandler();

	// The flag is not cleared by the handler, because its interrupt is off; the status reads it.
	EXPECT(completeCount == 0);
	EXPECT((DMA1->ISR & SimFlagBit(4, 1)) != 0);
	EXPECT(dma.GetStatus() == ResultStatus::ok);
}


void TestHalfTransferIsEnabledOnlyWithItsCallbackAndOnceInNormalMode() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	int halfCount = 0;
	dma.onHalfTransfer = [&halfCount]() { halfCount++; };

	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_HTIE) != 0);

	SimRaiseFlag(DMA1, 4, 2);
	dma.IrqHandler();
	EXPECT(halfCount == 1);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_HTIE) == 0);
	EXPECT((DMA1->ISR & SimFlagBit(4, 2)) == 0);

	// Without a callback the half-transfer interrupt is not enabled at all.
	DMAAdapterF1 plain(DMA1, 5);
	EXPECT(plain.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Rx)) == ResultStatus::ok);
	EXPECT(plain.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT((DMA1->channels[4].CCR & DMA_CCR_HTIE) == 0);
}


void TestCircularRunStaysOkUntilStopped() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	int completeCount = 0;
	dma.onTransferComplete = [&completeCount]() { completeCount++; };

	DMAAdapterF1::Parameters parameters = TxParameters(DMAAdapterF1::Peripheral::Usart1Tx);
	parameters.circularMode = true;

	EXPECT(dma.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT(dma.IsRunCircular());
	EXPECT(dma.GetStatus() == ResultStatus::ok);

	// A circular channel completes many times: the callback runs and the channel stays enabled.
	SimRaiseFlag(DMA1, 4, 1);
	dma.IrqHandler();
	EXPECT(completeCount == 1);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_EN) != 0);
	EXPECT(dma.GetStatus() == ResultStatus::ok);

	dma.Stop();
	EXPECT(dma.GetStatus() == ResultStatus::stop);
}


void TestTransferErrorDisablesTheChannelAndReportsError() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	int errorCount = 0;
	dma.onError = [&errorCount]() { errorCount++; };

	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);

	SimRaiseFlag(DMA1, 4, 3);
	dma.IrqHandler();

	EXPECT(errorCount == 1);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_EN) == 0);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_TEIE) == 0);
	EXPECT(dma.GetStatus() == ResultStatus::error);
	EXPECT((DMA1->ISR & SimFlagBit(4, 3)) == 0);
	EXPECT(simGlobalFlagClears == 0);
}


void TestFlagsOfOtherChannelsAreIgnored() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 3);
	int completeCount = 0;
	dma.onTransferComplete = [&completeCount]() { completeCount++; };
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Spi1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);

	// Channel 2 completes; channel 3 of the same controller is not touched.
	SimRaiseFlag(DMA1, 2, 1);
	dma.IrqHandler();
	EXPECT(completeCount == 0);
	EXPECT((DMA1->ISR & SimFlagBit(2, 1)) != 0);
	EXPECT(dma.GetStatus() == ResultStatus::busy);
}


void TestStaleFlagsAreClearedAtStart() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);

	DMA1->ISR = SimFlagBit(4, 1) | SimFlagBit(4, 3) | SimFlagBit(2, 1);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);

	EXPECT((DMA1->ISR & (SimFlagBit(4, 1) | SimFlagBit(4, 2) | SimFlagBit(4, 3))) == 0);
	EXPECT((DMA1->ISR & SimFlagBit(2, 1)) != 0);
	EXPECT(dma.GetStatus() == ResultStatus::busy);
}


void TestDma2ChannelFiveUsesItsOwnClock() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA2, 5);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Adc3)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT(DMA2->channels[4].CNDTR == 8);
	EXPECT((DMA2->channels[4].CCR & DMA_CCR_EN) != 0);

	simAhbEnabled = LL_AHB1_GRP1_PERIPH_DMA1;
	DMAAdapterF1 off(DMA2, 4);
	EXPECT(off.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Sdio)) == ResultStatus::notReady);
}


void TestGlobalFlagIsNeverWrittenAcrossRuns() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);

	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	SimCompleteNormal(DMA1, 4);
	dma.IrqHandler();

	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	SimRaiseFlag(DMA1, 4, 3);
	dma.IrqHandler();

	EXPECT(simGlobalFlagClears == 0);
	EXPECT(simProtectedWrites == 0);
}


// Deinitialization resets only the adapter's channel. The neighbour channel of the same controller keeps its registers and its
// flags, and the global flag clear is the one of this channel.
void TestDeinitializationResetsOnlyItsChannel() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	DMAAdapterF1 neighbour(DMA1, 3);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(neighbour.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Spi1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT(neighbour.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	SimRaiseFlag(DMA1, 4, 1);
	SimRaiseFlag(DMA1, 3, 2);

	uint32 neighbourCcr = DMA1->channels[2].CCR;
	uint32 neighbourCndtr = DMA1->channels[2].CNDTR;
	uint32 neighbourCpar = DMA1->channels[2].CPAR;
	uint32 neighbourCmar = DMA1->channels[2].CMAR;

	EXPECT(dma.Deinitialization() == ResultStatus::ok);

	EXPECT(simDeInitCalls == 1);
	EXPECT(simDeInitController == DMA1);
	EXPECT(simDeInitChannel == 4);
	EXPECT(DMA1->channels[3].CCR == 0);
	EXPECT(DMA1->channels[3].CNDTR == 0);
	EXPECT(DMA1->channels[3].CPAR == 0);
	EXPECT(DMA1->channels[3].CMAR == 0);
	EXPECT((DMA1->ISR & (0xFU << 12)) == 0);
	EXPECT(simGlobalFlagClears == 1);

	EXPECT(DMA1->channels[2].CCR == neighbourCcr);
	EXPECT(DMA1->channels[2].CNDTR == neighbourCndtr);
	EXPECT(DMA1->channels[2].CPAR == neighbourCpar);
	EXPECT(DMA1->channels[2].CMAR == neighbourCmar);
	EXPECT((DMA1->ISR & SimFlagBit(3, 2)) != 0);
	EXPECT(DMA2->channels[0].CCR == 0);
	EXPECT(simProtectedWrites == 0);
}


void TestDeinitializedAdapterRefusesUntilSetParameters() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Deinitialization() == ResultStatus::ok);

	uint32 writesBefore = simProtectedWrites;
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::noInit);
	EXPECT(dma.Stop() == ResultStatus::noInit);
	EXPECT(dma.GetStatus() == ResultStatus::noInit);
	EXPECT(simProtectedWrites == writesBefore);
	EXPECT(DMA1->channels[3].CCR == 0);

	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_EN) != 0);
	EXPECT(dma.GetStatus() == ResultStatus::busy);
}


// The hooks run in order: before, the port's part, then the after-hook, which sees the adapter already deinitialized.
void TestHooksRunInOrderAndAFailingBeforeHookChangesNothing() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);

	dma.beforePeripheryDeinitialization = []() { return ResultStatus::busy; };
	EXPECT(dma.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitCalls == 0);
	EXPECT((DMA1->channels[3].CCR & DMA_CCR_EN) != 0);
	EXPECT(dma.GetStatus() == ResultStatus::busy);

	uint32 trace = 0;
	dma.beforePeripheryDeinitialization = [&trace]() {
		trace = simDeInitCalls == 0 ? 1 : 9;
		return ResultStatus::ok;
	};
	dma.afterPeripheryDeinitialization = [&trace, &dma]() {
		trace = (simDeInitCalls == 1 && dma.GetStatus() == ResultStatus::noInit) ? 2 : 8;
		return ResultStatus::ok;
	};
	EXPECT(dma.Deinitialization() == ResultStatus::ok);
	EXPECT(trace == 2);
	EXPECT(simDeInitCalls == 1);
}


// A failing after-hook is reported, but the peripheral is already off and the adapter is deinitialized.
void TestFailingAfterHookIsReportedAfterTheReset() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	dma.afterPeripheryDeinitialization = []() { return ResultStatus::error; };

	EXPECT(dma.Deinitialization() == ResultStatus::error);
	EXPECT(DMA1->channels[3].CCR == 0);
	EXPECT(dma.GetStatus() == ResultStatus::noInit);
}


// When the vendor call fails, the adapter keeps its state and does not run the after-hook.
void TestLlErrorKeepsTheStateAndTheAfterHook() {
	ResetWithClocks();

	DMAAdapterF1 dma(DMA1, 4);
	EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
	int afterCount = 0;
	dma.afterPeripheryDeinitialization = [&afterCount]() {
		afterCount++;
		return ResultStatus::ok;
	};

	simDeInitFails = true;
	EXPECT(dma.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);
	EXPECT(dma.GetStatus() != ResultStatus::noInit);
}


// A never-initialized adapter has nothing to turn off. An initialized one is reset by its destructor, and a deinitialized one is not
// reset again.
void TestDestructorDeinitializesOnlyAnInitializedChannel() {
	ResetWithClocks();

	{
		DMAAdapterF1 idle(DMA1, 4);
	}
	EXPECT(simDeInitCalls == 0);

	{
		DMAAdapterF1 dma(DMA1, 4);
		EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
		EXPECT(dma.Start(txBuffer, rxBuffer, 8) == ResultStatus::ok);
	}
	EXPECT(simDeInitCalls == 1);
	EXPECT(DMA1->channels[3].CCR == 0);

	{
		DMAAdapterF1 dma(DMA1, 4);
		EXPECT(dma.SetParameters(TxParameters(DMAAdapterF1::Peripheral::Usart1Tx)) == ResultStatus::ok);
		EXPECT(dma.Deinitialization() == ResultStatus::ok);
	}
	EXPECT(simDeInitCalls == 2);
}


}


int main() {
	TestChannelRangeIsRefusedWithoutWrites();
	TestClockOffIsNotReadyWithoutWrites();
	TestRequestOnAnotherChannelIsRefused();
	TestRequestOnItsChannelIsAccepted();
	TestMemoryToMemoryRunsOnAnyChannelButNotCircular();
	TestWidthMismatchAndBadPriorityAreRefused();
	TestStartProgramsTheChannelAndEnablesIt();
	TestSixteenBitItemsSetPeripheralAndMemorySizes();
	TestPeripheralSideIsTheDestinationForTransmit();
	TestSizeIsCountedInItemsAndBadSizesAreRefused();
	TestCountLimitIsSixtyFiveThousandItems();
	TestBusyWhileEnabledLeavesTheChannelAlone();
	TestStopAbortsTheRunAndSilencesItsInterrupts();
	TestIdleAdapterReportsStop();
	TestCompletionCallsBackAndLatchesOk();
	TestCompletionWithoutItsInterruptStillLatchesOk();
	TestHalfTransferIsEnabledOnlyWithItsCallbackAndOnceInNormalMode();
	TestCircularRunStaysOkUntilStopped();
	TestTransferErrorDisablesTheChannelAndReportsError();
	TestFlagsOfOtherChannelsAreIgnored();
	TestStaleFlagsAreClearedAtStart();
	TestDma2ChannelFiveUsesItsOwnClock();
	TestGlobalFlagIsNeverWrittenAcrossRuns();
	TestDeinitializationResetsOnlyItsChannel();
	TestDeinitializedAdapterRefusesUntilSetParameters();
	TestHooksRunInOrderAndAFailingBeforeHookChangesNothing();
	TestFailingAfterHookIsReportedAfterTheReset();
	TestLlErrorKeepsTheStateAndTheAfterHook();
	TestDestructorDeinitializesOnlyAnInitializedChannel();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDmaAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDmaAdapterF1: all checks passed\n");
	return 0;
}
