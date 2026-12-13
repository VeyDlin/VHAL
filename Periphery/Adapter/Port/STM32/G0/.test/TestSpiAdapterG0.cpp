#include <VHAL.h>
#include <Stm32G0SpiSim.h>
#include <Adapter/Port/STM32/G0/SpiAdapterG0.h>
#include <cstdio>
#include <vector>


// Host tests of the G0 SPI adapter's Deinitialization(). The register model of SPI1 and SPI2 is in shim/Stm32G0SpiSim.h. The
// checks are: the transfers are aborted and the interrupt enables are off before the reset, the reset touches that SPI alone, a
// failing before-hook leaves it running, the hooks run around the reset, the operations return noInit until SetParameters(),
// and the destructor turns off only an initialized SPI.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


const uint32 InterruptEnableMask = SPI_CR2_TXEIE | SPI_CR2_RXNEIE | SPI_CR2_ERRIE;
const uint32 BusClockHz = 16000000;


void ResetCase() {
	simSpi1 = SPI_TypeDef();
	simSpi2 = SPI_TypeDef();
	simApb2Spi1Clock = true;
	simApb1Spi2Clock = true;
	simDeInitCalls.clear();
	simDeInitCr1AtReset = 0;
	simDeInitCr2AtReset = 0;
}


// A probe reads the state that the port keeps, which the public API does not show.
class SpiProbeG0 : public SpiAdapterG0 {
public:
	SpiProbeG0(SPI_TypeDef *spi): SpiAdapterG0(spi, BusClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// Master, full duplex, 8-bit frames: the configuration every case starts from.
SpiAdapterG0::Parameters MasterParameters() {
	SpiAdapterG0::Parameters parameters;
	parameters.mode = SpiAdapterG0::Mode::Master;
	parameters.direction = SpiAdapterG0::Direction::TxRx;
	return parameters;
}


// Deinitialization() aborts the transfers and stops the interrupts before the reset, resets SPI1 alone, and leaves SPI2 alone.
void TestDeinitializationResetsOnlyItsSpi() {
	ResetCase();
	SpiProbeG0 first(SPI1);
	SpiProbeG0 second(SPI2);
	SpiAdapterG0::Parameters slaveParameters = MasterParameters();
	slaveParameters.mode = SpiAdapterG0::Mode::Slave;
	EXPECT(first.SetParameters(slaveParameters).IsOk());
	EXPECT(second.SetParameters(MasterParameters()).IsOk());
	EXPECT((simSpi1.CR1 & SPI_CR1_SPE) != 0);
	EXPECT(first.SetContinuousAsyncRxMode(true) == ResultStatus::ok);
	EXPECT((simSpi1.CR2 & SPI_CR2_RXNEIE) != 0);
	uint32 secondCr1 = simSpi2.CR1;
	simDeInitCalls.clear();

	EXPECT(first.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0] == SPI1);
	EXPECT_EQ(simDeInitCr2AtReset & InterruptEnableMask, 0);
	EXPECT_EQ(simSpi1.CR1, 0);
	EXPECT_EQ(simSpi1.CR2, 0);
	EXPECT_EQ(simSpi2.CR1, secondCr1);
	EXPECT(first.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call: the SPI keeps running, and no reset runs.
void TestFailingBeforeHookLeavesSpiRunning() {
	ResetCase();
	SpiProbeG0 spi(SPI1);
	EXPECT(spi.SetParameters(MasterParameters()).IsOk());
	uint32 cr1Before = simSpi1.CR1;
	simDeInitCalls.clear();
	spi.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(spi.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitCalls.empty());
	EXPECT_EQ(simSpi1.CR1, cr1Before);
	EXPECT(spi.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs before the reset, and the after-hook runs once the SPI is reset.
void TestHooksRunAroundTheReset() {
	ResetCase();
	SpiProbeG0 spi(SPI1);
	EXPECT(spi.SetParameters(MasterParameters()).IsOk());
	simDeInitCalls.clear();
	size_t resetsSeenByBeforeHook = 99;
	size_t resetsSeenByAfterHook = 99;
	spi.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByBeforeHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};
	spi.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByAfterHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetsSeenByBeforeHook, 0);
	EXPECT_EQ(resetsSeenByAfterHook, 1);
}


// After the call, the transfer operations and SetDataWidth return noInit and touch no register. SetParameters() restores them.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	SpiProbeG0 spi(SPI1);
	EXPECT(spi.SetParameters(MasterParameters()).IsOk());
	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	simDeInitCalls.clear();

	uint8 data[1] = { 0x55 };
	EXPECT(spi.SetDataWidth(SpiAdapterG0::DataWidth::Bits16) == ResultStatus::noInit);
	EXPECT(spi.WriteArray(data, 1) == ResultStatus::noInit);
	EXPECT(spi.ReadArray(data, 1) == ResultStatus::noInit);
	EXPECT(spi.WriteArrayAsync(data, 1) == ResultStatus::noInit);
	EXPECT(spi.ReadArrayAsync(data, 1) == ResultStatus::noInit);
	EXPECT(spi.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
	EXPECT_EQ(simSpi1.CR1, 0);
	EXPECT_EQ(simSpi1.CR2, 0);
	EXPECT(simDeInitCalls.empty());

	EXPECT(spi.SetParameters(MasterParameters()).IsOk());
	EXPECT(spi.SetDataWidth(SpiAdapterG0::DataWidth::Bits16) == ResultStatus::ok);
	EXPECT_EQ(simSpi1.CR2 & SPI_CR2_DS_16BIT, SPI_CR2_DS_16BIT);
}


// The asynchronous transfers count in 16 bits. A longer transfer is refused with invalidParameter before anything starts: no
// interrupt is enabled and the control register keeps its value. A transfer of 65535 bytes is still accepted.
void TestAsyncSizeAboveSixteenBitsIsRefused() {
	ResetCase();
	SpiProbeG0 spi(SPI1);
	EXPECT(spi.SetParameters(MasterParameters()).IsOk());
	std::vector<uint8> big(65536, 0);
	uint32 controlBefore = simSpi1.CR2;

	EXPECT(spi.WriteArrayAsync(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(spi.ReadArrayAsync(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(spi.WriteReadArrayAsync(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpi1.CR2, controlBefore);

	SpiProbeG0 accepted(SPI1);
	EXPECT(accepted.SetParameters(MasterParameters()).IsOk());
	EXPECT(accepted.WriteArrayAsync(big.data(), 65535) == ResultStatus::ok);
}


// The asynchronous count is in bytes, and the limit is divided by the item size. A 16-bit item is two bytes, so 32768 items are
// refused and 32767 items are accepted. The blocking calls of this port are not limited.
void TestAsyncSixteenBitItemCountIsCountedInBytes() {
	ResetCase();
	SpiProbeG0 spi(SPI1);
	EXPECT(spi.SetParameters(MasterParameters()).IsOk());
	std::vector<uint16> big(32768, 0);
	uint32 controlBefore = simSpi1.CR2;

	EXPECT(spi.WriteArrayAsync(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(spi.ReadArrayAsync(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(spi.WriteReadArrayAsync(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpi1.CR2, controlBefore);

	std::vector<uint16> limit(32767, 0);
	SpiProbeG0 accepted(SPI1);
	EXPECT(accepted.SetParameters(MasterParameters()).IsOk());
	EXPECT(accepted.WriteArrayAsync(limit.data(), 32767) == ResultStatus::ok);
}


// The destructor turns off only an instance that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedSpi() {
	ResetCase();
	{
		SpiAdapterG0 neverInitialized(SPI1, BusClockHz);
	}
	EXPECT(simDeInitCalls.empty());

	{
		SpiAdapterG0 initialized(SPI1, BusClockHz);
		EXPECT(initialized.SetParameters(MasterParameters()).IsOk());
	}
	EXPECT_EQ(simDeInitCalls.size(), 1);

	{
		SpiAdapterG0 deinitialized(SPI1, BusClockHz);
		EXPECT(deinitialized.SetParameters(MasterParameters()).IsOk());
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simDeInitCalls.size(), 2);
}


} // namespace


int main() {
	TestDeinitializationResetsOnlyItsSpi();
	TestFailingBeforeHookLeavesSpiRunning();
	TestHooksRunAroundTheReset();
	TestOperationsReturnNoInitUntilSetParameters();
	TestAsyncSizeAboveSixteenBitsIsRefused();
	TestAsyncSixteenBitItemCountIsCountedInBytes();
	TestDestructorTurnsOffOnlyAnInitializedSpi();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 SPI checks passed\n");
	return 0;
}
