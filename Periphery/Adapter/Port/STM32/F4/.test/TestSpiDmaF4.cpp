#define VHAL_STM32_F4_DMA

#include <VHAL.h>
#include <Stm32F4SpiSim.h>
#include <Adapter/Port/STM32/F4/SPIAdapterF4.h>
#include <cstdio>
#include <string>
#include <vector>


// Host tests of the F4 SPI adapter's DMA window: the two DMA2 streams are configured once when the adapter is given them, a window
// arms both streams before chip select falls, the window enables the SPI requests in the order of RM0383 20.3.9, and a stuck DMA ends
// by the poll budget. The register models are in shim/Stm32F4SpiSim.h and shim/Stm32F4DmaSim.h.


namespace {


int failureCount = 0;
SPI_TypeDef regs;
DMAAdapterF4 receiveStream(DMA2, 0);
DMAAdapterF4 transmitStream(DMA2, 3);


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiDmaF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiDmaF4.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


// The position of the first event with the given text in the order log, or the size of the log when there is none.
std::size_t OrderOf(const char* text) {
	for (std::size_t index = 0; index < simDmaOrderLog.size(); index++) {
		if (simDmaOrderLog[index] == text) {
			return index;
		}
	}

	return simDmaOrderLog.size();
}


void ResetCase() {
	SimSpiResetModel();
	simDma1 = DMA_TypeDef();
	simDma2 = DMA_TypeDef();
	regs = SPI_TypeDef();
}


// The adapter with its two streams, configured as the BSP gives them: channel 3 of SPI1 on stream 0 (receive) and stream 3 (transmit).
void GiveStreams(SPIAdapterF4 &adapter) {
	EXPECT(adapter.SetDMA(&transmitStream, &receiveStream, ADMA::Peripheral::Channel3) == ResultStatus::ok);
}


// A window header of five bytes followed by 0xFF for the data, and the bytes the model clocks in.
// The vector is built at its full size: GCC 16.2 reports a false -Warray-bounds in the fill that resize() inlines after a
// five-element initializer list.
std::vector<uint8> WindowTransmit(std::size_t dataBytes) {
	std::vector<uint8> transmit(5 + dataBytes, 0xFF);
	transmit[0] = 0x0B;
	transmit[1] = 0x00;
	transmit[2] = 0x01;
	transmit[3] = 0x23;
	return transmit;
}


// The adapter streams are configured once: receive is peripheral-to-memory and transmit is memory-to-peripheral, both 8 bits.
void TestSetDmaConfiguresBothStreams() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	GiveStreams(adapter);

	EXPECT(receiveStream.GetParameters().direction == ADMA::Direction::PeripheralToMemory);
	EXPECT(transmitStream.GetParameters().direction == ADMA::Direction::MemoryToPeripheral);
	EXPECT(receiveStream.GetParameters().dataWidth == ADMA::DataWidth::B8);
	EXPECT(transmitStream.GetParameters().dataWidth == ADMA::DataWidth::B8);
	EXPECT(receiveStream.GetParameters().peripheral.Get() == ADMA::Peripheral::Channel3.Get());
	EXPECT(transmitStream.GetParameters().peripheral.Get() == ADMA::Peripheral::Channel3.Get());
	EXPECT_EQ(simDma2.CR[0] & DMA_SxCR_CHSEL, LL_DMA_CHANNEL_3);
	EXPECT_EQ(simDma2.CR[3] & DMA_SxCR_CHSEL, LL_DMA_CHANNEL_3);
}


// The window moves the header and the 0xFF clocks out and the data in, as one transfer of the SPI.
void TestWindowMovesBytesThroughDma() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	GiveStreams(adapter);
	std::vector<uint8> transmit = WindowTransmit(12);
	std::vector<uint8> receive(17, 0);
	simSpiRxQueue = std::deque<uint8>(17, 0x5A);
	SimDmaRegisterBuffer(transmit.data());
	SimDmaRegisterBuffer(receive.data());

	EXPECT(adapter.ArmWriteRead(transmit.data(), receive.data(), 17) == ResultStatus::ok);
	EXPECT(adapter.WriteReadArray<uint8>(transmit.data(), receive.data(), 17) == ResultStatus::ok);
	EXPECT(simSpiWritten == transmit);
	EXPECT_EQ(receive[5], 0x5A);
	EXPECT_EQ(receive[16], 0x5A);
	EXPECT_EQ(simDma2.NDTR[0], 0);
	EXPECT_EQ(simDma2.NDTR[3], 0);
}


// Both streams are enabled before either SPI request is set, the receive stream first, and the receive request is set before the
// transmit request: the order of RM0383 20.3.9 and Figures 205 and 206.
void TestStreamsEnabledBeforeRequestsInManualOrder() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	GiveStreams(adapter);
	std::vector<uint8> transmit = WindowTransmit(4);
	std::vector<uint8> receive(9, 0);
	SimDmaRegisterBuffer(transmit.data());
	SimDmaRegisterBuffer(receive.data());

	EXPECT(adapter.ArmWriteRead(transmit.data(), receive.data(), 9) == ResultStatus::ok);
	EXPECT(adapter.WriteReadArray<uint8>(transmit.data(), receive.data(), 9) == ResultStatus::ok);

	std::size_t receiveEnable = OrderOf("stream periph-to-mem");
	std::size_t transmitEnable = OrderOf("stream mem-to-periph");
	std::size_t receiveRequest = OrderOf("SPI RX DMA request");
	std::size_t transmitRequest = OrderOf("SPI TX DMA request");
	EXPECT(receiveEnable < transmitEnable);
	EXPECT(transmitEnable < receiveRequest);
	EXPECT(receiveRequest < transmitRequest);
	EXPECT(transmitRequest < simDmaOrderLog.size());
}


// A stuck DMA does not hang the window: the wait ends by its poll budget, the streams are stopped and both requests are cleared.
void TestStuckDmaEndsByTimeout() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	GiveStreams(adapter);
	adapter.SetTimeout(1);
	simSpiDmaStuck = true;
	std::vector<uint8> transmit = WindowTransmit(4);
	std::vector<uint8> receive(9, 0);
	SimDmaRegisterBuffer(transmit.data());
	SimDmaRegisterBuffer(receive.data());

	EXPECT(adapter.ArmWriteRead(transmit.data(), receive.data(), 9) == ResultStatus::ok);
	EXPECT(adapter.WriteReadArray<uint8>(transmit.data(), receive.data(), 9) == ResultStatus::timeout);
	EXPECT(!SimDmaStreamEnabled(&simDma2, 0));
	EXPECT(!SimDmaStreamEnabled(&simDma2, 3));
	EXPECT_EQ(regs.CR2 & (SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN), 0);
}


// A second arm while the streams of the first still run is busy, and it starts nothing.
void TestArmWhileStreamsRunIsBusy() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	GiveStreams(adapter);
	std::vector<uint8> transmit = WindowTransmit(4);
	std::vector<uint8> receive(9, 0);

	EXPECT(adapter.ArmWriteRead(transmit.data(), receive.data(), 9) == ResultStatus::ok);
	EXPECT(adapter.ArmWriteRead(transmit.data(), receive.data(), 9) == ResultStatus::busy);
}


// The arm refuses an empty window and one above the 16-bit counters, and it starts no stream.
void TestArmRefusesBadSizes() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	GiveStreams(adapter);
	std::vector<uint8> buffer(70000, 0);

	EXPECT(adapter.ArmWriteRead(buffer.data(), buffer.data(), 0) == ResultStatus::invalidParameter);
	EXPECT(adapter.ArmWriteRead(buffer.data(), buffer.data(), 65536) == ResultStatus::outOfRange);
	EXPECT_EQ(simDmaOrderLog.size(), 0);
}


// Disarming after chip select rises clears both SPI request enables.
void TestDisarmClearsRequests() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	GiveStreams(adapter);
	std::vector<uint8> transmit = WindowTransmit(4);
	std::vector<uint8> receive(9, 0);
	SimDmaRegisterBuffer(transmit.data());
	SimDmaRegisterBuffer(receive.data());

	EXPECT(adapter.ArmWriteRead(transmit.data(), receive.data(), 9) == ResultStatus::ok);
	EXPECT(adapter.WriteReadArray<uint8>(transmit.data(), receive.data(), 9) == ResultStatus::ok);
	EXPECT(regs.CR2 & (SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN));
	EXPECT(adapter.DisarmWriteRead() == ResultStatus::ok);
	EXPECT_EQ(regs.CR2 & (SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN), 0);
}


// Without streams the window runs on the CPU as it did before: no stream is touched.
void TestNoStreamsRunsOnCpu() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	simSpiRxQueue = { 0x41, 0x42 };
	uint8 transmit[2] = { 0x01, 0x02 };
	uint8 receive[2] = { 0, 0 };

	EXPECT(adapter.WriteReadArray<uint8>(transmit, receive, 2) == ResultStatus::ok);
	EXPECT(simSpiWritten == std::vector<uint8>({ 0x01, 0x02 }));
	EXPECT_EQ(receive[0], 0x41);
	EXPECT_EQ(receive[1], 0x42);
	EXPECT_EQ(simDmaOrderLog.size(), 0);
}


} // namespace


int main() {
	TestSetDmaConfiguresBothStreams();
	TestWindowMovesBytesThroughDma();
	TestStreamsEnabledBeforeRequestsInManualOrder();
	TestStuckDmaEndsByTimeout();
	TestArmWhileStreamsRunIsBusy();
	TestArmRefusesBadSizes();
	TestDisarmClearsRequests();
	TestNoStreamsRunsOnCpu();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiDmaF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiDmaF4: all checks passed\n");
	return 0;
}
