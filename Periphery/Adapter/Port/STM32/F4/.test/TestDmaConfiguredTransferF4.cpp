#include <VHAL.h>
#include <Stm32F4DmaSim.h>
#include <Adapter/Port/STM32/F4/DMAAdapterF4.h>
#include <cstdint>
#include <cstdio>


// Host tests of the lean re-arm of the F4 DMA adapter: a stream configured once is started again with the addresses and the count
// only. The stream must be configured, stopped, and then it takes the new addresses, clears its flags and enables. The register
// model is in shim/Stm32F4DmaSim.h.


namespace {


int failureCount = 0;
uint8 receiveBuffer[8] = { 0 };
uint8 transmitBuffer[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
uint8 otherBuffer[8] = { 0 };
uint8 peripheralRegister = 0;
uint8 otherPeripheralRegister = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDmaConfiguredTransferF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDmaConfiguredTransferF4.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression,
			actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


uint32 AddressOf(const void* address) {
	return static_cast<uint32>(reinterpret_cast<uintptr_t>(address));
}


// Stream 0 of DMA2 is the receive stream: its transfer-complete flag is bit 5 of LISR.
constexpr uint32 Stream0TransferCompleteFlag = 1U << 5;


void ResetCase() {
	simDma1 = DMA_TypeDef();
	simDma2 = DMA_TypeDef();
	simDmaOrderLog.clear();
}


DMAAdapterF4::Parameters PeripheralToMemory() {
	DMAAdapterF4::Parameters parameters;
	parameters.peripheral = DMAAdapterF4::Peripheral::Channel3;
	parameters.direction = DMAAdapterF4::Direction::PeripheralToMemory;
	parameters.addressMode = DMAAdapterF4::AddressMode::FixedToIncrementing;
	parameters.dataWidth = DMAAdapterF4::DataWidth::B8;
	parameters.enableTransferCompleteIT = false;
	return parameters;
}


DMAAdapterF4::Parameters MemoryToPeripheral() {
	DMAAdapterF4::Parameters parameters;
	parameters.peripheral = DMAAdapterF4::Peripheral::Channel3;
	parameters.direction = DMAAdapterF4::Direction::MemoryToPeripheral;
	parameters.addressMode = DMAAdapterF4::AddressMode::IncrementingToFixed;
	parameters.dataWidth = DMAAdapterF4::DataWidth::B8;
	parameters.enableTransferCompleteIT = false;
	return parameters;
}


// A stream that was never configured refuses the re-arm: there is no configuration to re-arm.
void TestNeverConfiguredRefused() {
	ResetCase();
	DMAAdapterF4 stream(DMA2, 0);

	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, receiveBuffer, 4) == ResultStatus::invalidParameter);
	EXPECT_EQ(simDma2.CR[0] & DMA_SxCR_EN, 0);
}


// A stream still enabled by its last transfer is busy, and the re-arm writes nothing to it.
void TestEnabledStreamIsBusy() {
	ResetCase();
	DMAAdapterF4 stream(DMA2, 0);
	EXPECT(stream.SetParameters(PeripheralToMemory()) == ResultStatus::ok);
	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, receiveBuffer, 4) == ResultStatus::ok);
	uint32 before = simDma2.M0AR[0];

	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, otherBuffer, 2) == ResultStatus::busy);
	EXPECT_EQ(simDma2.M0AR[0], before);
	EXPECT_EQ(simDma2.NDTR[0], 4);
}


// A stopped stream takes the new memory address and count, clears its flags, and is enabled.
void TestRearmProgramsAndEnables() {
	ResetCase();
	DMAAdapterF4 stream(DMA2, 0);
	EXPECT(stream.SetParameters(PeripheralToMemory()) == ResultStatus::ok);
	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, receiveBuffer, 4) == ResultStatus::ok);
	simDma2.CR[0] &= ~DMA_SxCR_EN;
	simDma2.LISR |= Stream0TransferCompleteFlag;

	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, otherBuffer, 6) == ResultStatus::ok);
	EXPECT_EQ(simDma2.M0AR[0], AddressOf(otherBuffer));
	EXPECT_EQ(simDma2.NDTR[0], 6);
	EXPECT(SimDmaStreamEnabled(&simDma2, 0));
	EXPECT_EQ(simDma2.LIFCR & Stream0TransferCompleteFlag, Stream0TransferCompleteFlag);
	EXPECT_EQ(simDmaOrderLog.size(), 2);
}


// The peripheral address is written when it changes, and the stream keeps the direction it was configured with.
void TestRearmWritesChangedPeripheralAddress() {
	ResetCase();
	DMAAdapterF4 stream(DMA2, 0);
	EXPECT(stream.SetParameters(PeripheralToMemory()) == ResultStatus::ok);
	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, receiveBuffer, 4) == ResultStatus::ok);
	simDma2.CR[0] &= ~DMA_SxCR_EN;

	EXPECT(stream.StartConfiguredTransfer(&otherPeripheralRegister, receiveBuffer, 4) == ResultStatus::ok);
	EXPECT_EQ(simDma2.PAR[0], AddressOf(&otherPeripheralRegister));
	EXPECT_EQ(simDma2.CR[0] & DMA_SxCR_DIR, LL_DMA_DIRECTION_PERIPH_TO_MEMORY);
}


// A memory-to-peripheral stream takes the source as its memory address and the register as its peripheral address.
void TestRearmMemoryToPeripheral() {
	ResetCase();
	DMAAdapterF4 stream(DMA2, 3);
	EXPECT(stream.SetParameters(MemoryToPeripheral()) == ResultStatus::ok);
	EXPECT(stream.StartConfiguredTransfer(transmitBuffer, &peripheralRegister, 8) == ResultStatus::ok);
	EXPECT_EQ(simDma2.M0AR[3], AddressOf(transmitBuffer));
	EXPECT_EQ(simDma2.PAR[3], AddressOf(&peripheralRegister));
	EXPECT_EQ(simDma2.NDTR[3], 8);
	EXPECT(SimDmaStreamEnabled(&simDma2, 3));
}


// The count is in peripheral items, so a size that is not a whole number of items is refused, and no size is zero.
void TestRearmRefusesBadSize() {
	ResetCase();
	DMAAdapterF4 stream(DMA2, 0);
	EXPECT(stream.SetParameters(PeripheralToMemory()) == ResultStatus::ok);

	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, receiveBuffer, 0) == ResultStatus::invalidParameter);
	EXPECT(stream.StartConfiguredTransfer(&peripheralRegister, receiveBuffer, 65536 + 1) == ResultStatus::invalidParameter);
	EXPECT_EQ(simDma2.CR[0] & DMA_SxCR_EN, 0);
}


} // namespace


int main() {
	TestNeverConfiguredRefused();
	TestEnabledStreamIsBusy();
	TestRearmProgramsAndEnables();
	TestRearmWritesChangedPeripheralAddress();
	TestRearmMemoryToPeripheral();
	TestRearmRefusesBadSize();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDmaConfiguredTransferF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDmaConfiguredTransferF4: all checks passed\n");
	return 0;
}
