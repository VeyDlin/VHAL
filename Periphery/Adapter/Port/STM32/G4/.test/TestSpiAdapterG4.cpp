#include <VHAL.h>
#include <Stm32G4SpiSim.h>
#include <Adapter/Port/STM32/G4/SPIAdapterG4.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 SPI adapter's Deinitialization(): the instance is reset alone, a refused reset keeps the adapter
// initialized, an in-flight transfer is aborted, the hooks run in order, the refusals return noInit, a data width set while the
// adapter is deinitialized is refused and not kept, and the destructor resets an initialized instance only.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class SpiStateProbe: public SPIAdapterG4 {
public:
	SpiStateProbe(SPI_TypeDef *spi): SPIAdapterG4(spi) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


void ResetSimulation() {
	SimSpiResetInstance(&simSpi1);
	SimSpiResetInstance(&simSpi2);
	SimSpiResetInstance(&simUnknownSpi);
	simClockSpi1Enabled = true;
	simClockSpi2Enabled = true;
	simSpiDeInitCalls.clear();
	simSpiDeInitFails = false;
	simLastInit = LL_SPI_InitTypeDef{};
}


SPIAdapterG4::Parameters DefaultParameters() {
	return SPIAdapterG4::Parameters();
}


// The reset clears the instance it was given, and no other instance. The neighbour keeps its configuration.
void TestDeinitializationResetsOnlyOwnInstance() {
	ResetSimulation();
	SpiStateProbe spi(SPI1);
	SpiStateProbe neighbour(SPI2);
	EXPECT(!neighbour.SetParameters(DefaultParameters()).IsErr());
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	uint32 neighbourCr1 = simSpi2.CR1;
	uint32 neighbourCr2 = simSpi2.CR2;
	simSpiDeInitCalls.clear();

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simSpi1.CR1, 0);
	EXPECT_EQ(simSpi1.CR2, 0);
	EXPECT_EQ(simSpi2.CR1, neighbourCr1);
	EXPECT_EQ(simSpi2.CR2, neighbourCr2);
	EXPECT_EQ(simSpiDeInitCalls.size(), 1);
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0] == SPI1);
	EXPECT(spi.State() == IAdapter::PeripheryState::deinitialized);
}


// The port keeps the adapter initialized when its reset is refused: the call returns error and the after-hook does not run.
void TestRefusedResetReturnsErrorAndKeepsState() {
	ResetSimulation();
	SpiStateProbe spi(SPI1);
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	int afterCount = 0;
	spi.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	simSpiDeInitFails = true;

	EXPECT(spi.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(spi.State() == IAdapter::PeripheryState::initialized);
	EXPECT(simSpi1.CR1 & SPI_CR1_SPE);
	simSpiDeInitFails = false;
}


// After Deinitialization() the operations that return a status refuse with noInit. A data width set in that state is refused
// and not kept, so the next SetParameters() configures the 8-bit frame of the default.
void TestOperationsRefuseThenWorkAfterSetParameters() {
	ResetSimulation();
	SpiStateProbe spi(SPI1);
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	EXPECT(spi.Deinitialization() == ResultStatus::ok);

	EXPECT(spi.Write(static_cast<uint8>(0x55)) == ResultStatus::noInit);
	EXPECT(spi.SetDataWidth(SPIAdapterG4::DataWidth::Bits16) == ResultStatus::noInit);
	EXPECT(spi.SetClock(1000000).IsErr());
	EXPECT(spi.SetClock(1000000).Error() == ResultStatus::noInit);
	EXPECT(simSpi1.CR1 == 0);

	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	EXPECT(spi.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(simLastInit.DataWidth, LL_SPI_DATAWIDTH_8BIT);
}


// A failing before-hook stops the call with its status, and nothing is changed. A failing after-hook returns its status, runs
// last, and sees the state already deinitialized.
void TestHookOrderAndFailingHooks() {
	ResetSimulation();
	SpiStateProbe spi(SPI1);
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	uint32 configuredCr1 = simSpi1.CR1;
	simSpiDeInitCalls.clear();
	int afterCount = 0;
	spi.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::busy; };
	spi.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(spi.Deinitialization() == ResultStatus::busy);
	EXPECT(simSpiDeInitCalls.empty());
	EXPECT_EQ(simSpi1.CR1, configuredCr1);
	EXPECT_EQ(afterCount, 0);
	EXPECT(spi.State() == IAdapter::PeripheryState::initialized);

	spi.beforePeripheryDeinitialization = nullptr;
	IAdapter::PeripheryState stateInAfterHook = IAdapter::PeripheryState::notInitialized;
	spi.afterPeripheryDeinitialization = [&spi, &stateInAfterHook] () -> ResultStatus {
		stateInAfterHook = spi.State();
		return ResultStatus::error;
	};
	EXPECT(spi.Deinitialization() == ResultStatus::error);
	EXPECT(stateInAfterHook == IAdapter::PeripheryState::deinitialized);
	EXPECT(spi.State() == IAdapter::PeripheryState::deinitialized);
}


// A receive that is in flight when the port is deinitialized is aborted: the next asynchronous read is accepted, not refused busy.
void TestDeinitializationAbortsAsyncReadInFlight() {
	ResetSimulation();
	SpiStateProbe spi(SPI1);
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	uint8 buffer[4] = {};
	EXPECT(spi.ReadArrayAsync(buffer, 4) == ResultStatus::ok);

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	EXPECT(spi.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
}


// The asynchronous transfers count in 16 bits. A longer transfer is refused with invalidParameter before anything starts: no
// interrupt is enabled and the control register keeps its value. A transfer of 65535 bytes is still accepted.
void TestAsyncSizeAboveSixteenBitsIsRefused() {
	ResetSimulation();
	SpiStateProbe spi(SPI1);
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	std::vector<uint8> big(65536, 0);
	uint32 controlBefore = simSpi1.CR2;

	EXPECT(spi.WriteArrayAsync(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(spi.ReadArrayAsync(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(spi.WriteReadArrayAsync(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpi1.CR2, controlBefore);

	SpiStateProbe accepted(SPI1);
	EXPECT(!accepted.SetParameters(DefaultParameters()).IsErr());
	EXPECT(accepted.WriteArrayAsync(big.data(), 65535) == ResultStatus::ok);
}


// The asynchronous count is in bytes, and the limit is divided by the item size. A 16-bit item is two bytes, so 32768 items are
// refused and 32767 items are accepted. The blocking calls of this port are not limited.
void TestAsyncSixteenBitItemCountIsCountedInBytes() {
	ResetSimulation();
	SpiStateProbe spi(SPI1);
	EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
	std::vector<uint16> big(32768, 0);
	uint32 controlBefore = simSpi1.CR2;

	EXPECT(spi.WriteArrayAsync(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(spi.ReadArrayAsync(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(spi.WriteReadArrayAsync(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpi1.CR2, controlBefore);

	std::vector<uint16> limit(32767, 0);
	SpiStateProbe accepted(SPI1);
	EXPECT(!accepted.SetParameters(DefaultParameters()).IsErr());
	EXPECT(accepted.WriteArrayAsync(limit.data(), 32767) == ResultStatus::ok);
}


// The destructor of an initialized adapter resets its instance, and the destructor of a never-initialized one resets nothing.
void TestDestructorResetsOnlyInitializedInstance() {
	ResetSimulation();
	{
		SPIAdapterG4 spi(SPI1);
		EXPECT(!spi.SetParameters(DefaultParameters()).IsErr());
		simSpiDeInitCalls.clear();
	}
	EXPECT_EQ(simSpiDeInitCalls.size(), 1);
	EXPECT_EQ(simSpi1.CR1, 0);

	simSpiDeInitCalls.clear();
	{
		SPIAdapterG4 never(SPI2);
	}
	EXPECT(simSpiDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOnlyOwnInstance();
	TestRefusedResetReturnsErrorAndKeepsState();
	TestOperationsRefuseThenWorkAfterSetParameters();
	TestHookOrderAndFailingHooks();
	TestDeinitializationAbortsAsyncReadInFlight();
	TestAsyncSizeAboveSixteenBitsIsRefused();
	TestAsyncSixteenBitItemCountIsCountedInBytes();
	TestDestructorResetsOnlyInitializedInstance();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiAdapterG4: all checks passed\n");
	return 0;
}
