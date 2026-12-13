#include <VHAL.h>
#include <Stm32G0I2sSim.h>
#include <Adapter/Port/STM32/G0/I2sAdapterG0.h>
#include <cstdio>


// Host tests of the G0 I2S adapter's Deinitialization(). The register model of the SPI blocks, with the I2S names, is in
// shim/Stm32G0I2sSim.h. The checks are: the block is reset with its interrupts off and its transfers reset, the reset touches
// that block alone, a failing before-hook leaves it running, the hooks run around the reset, the operations return noInit until
// SetParameters(), and the destructor turns off only an initialized block.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2SAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2SAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


const uint32 InterruptEnableMask = SPI_CR2_TXEIE | SPI_CR2_RXNEIE | SPI_CR2_ERRIE;
const uint32 BusClockHz = 16000000;


uint16 frame[4] = { 1, 2, 3, 4 };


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
class I2sProbeG0 : public I2sAdapterG0 {
public:
	I2sProbeG0(SPI_TypeDef *i2s): I2sAdapterG0(i2s, BusClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// Master transmitter, Philips standard, 16-bit frames at 16 kHz: the configuration every case starts from.
I2sAdapterG0::Parameters MasterTransmitParameters() {
	I2sAdapterG0::Parameters parameters;
	parameters.mode = I2sAdapterG0::Mode::Master;
	parameters.direction = I2sAdapterG0::Direction::Tx;
	parameters.sampleRateHz = 16000;
	return parameters;
}


// Deinitialization() resets its transfers with the interrupts off, resets SPI2 alone, and leaves SPI1 alone.
void TestDeinitializationResetsOnlyItsBlock() {
	ResetCase();
	I2sProbeG0 i2s(SPI2);
	EXPECT(i2s.SetParameters(MasterTransmitParameters()) == ResultStatus::ok);
	EXPECT(i2s.TransmitAsync(frame, 4) == ResultStatus::ok);
	EXPECT((simSpi2.CR2 & SPI_CR2_TXEIE) != 0);
	uint32 firstCr1 = simSpi1.CR1;
	simDeInitCalls.clear();

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0] == SPI2);
	EXPECT_EQ(simDeInitCr2AtReset & InterruptEnableMask, 0);
	EXPECT_EQ(simSpi2.CR1, 0);
	EXPECT_EQ(simSpi1.CR1, firstCr1);
	EXPECT(i2s.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call: the block keeps running, and no reset runs.
void TestFailingBeforeHookLeavesBlockRunning() {
	ResetCase();
	I2sProbeG0 i2s(SPI2);
	EXPECT(i2s.SetParameters(MasterTransmitParameters()) == ResultStatus::ok);
	uint32 cr1Before = simSpi2.CR1;
	simDeInitCalls.clear();
	i2s.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(i2s.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitCalls.empty());
	EXPECT_EQ(simSpi2.CR1, cr1Before);
	EXPECT(i2s.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs before the reset, and the after-hook runs once the block is reset.
void TestHooksRunAroundTheReset() {
	ResetCase();
	I2sProbeG0 i2s(SPI2);
	EXPECT(i2s.SetParameters(MasterTransmitParameters()) == ResultStatus::ok);
	simDeInitCalls.clear();
	size_t resetsSeenByBeforeHook = 99;
	size_t resetsSeenByAfterHook = 99;
	i2s.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByBeforeHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};
	i2s.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByAfterHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetsSeenByBeforeHook, 0);
	EXPECT_EQ(resetsSeenByAfterHook, 1);
}


// After the call, every transfer and stop operation returns noInit and touches no register. SetParameters() restores them.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	I2sProbeG0 i2s(SPI2);
	EXPECT(i2s.SetParameters(MasterTransmitParameters()) == ResultStatus::ok);
	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	simDeInitCalls.clear();

	uint16 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(i2s.Transmit(buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.Receive(buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.TransmitReceive(buffer, buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.ReceiveAsync(buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.TransmitReceiveAsync(buffer, buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.TransmitCircular(buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.ReceiveCircular(buffer, 4) == ResultStatus::noInit);
	EXPECT(i2s.StopTransmit() == ResultStatus::noInit);
	EXPECT(i2s.StopReceive() == ResultStatus::noInit);
	EXPECT_EQ(simSpi2.CR1, 0);
	EXPECT(simDeInitCalls.empty());

	EXPECT(i2s.SetParameters(MasterTransmitParameters()) == ResultStatus::ok);
	EXPECT(i2s.State() == IAdapter::PeripheryState::initialized);
}


// The destructor turns off only a block that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedBlock() {
	ResetCase();
	{
		I2sAdapterG0 neverInitialized(SPI2, BusClockHz);
	}
	EXPECT(simDeInitCalls.empty());

	{
		I2sAdapterG0 initialized(SPI2, BusClockHz);
		EXPECT(initialized.SetParameters(MasterTransmitParameters()) == ResultStatus::ok);
	}
	EXPECT_EQ(simDeInitCalls.size(), 1);

	{
		I2sAdapterG0 deinitialized(SPI2, BusClockHz);
		EXPECT(deinitialized.SetParameters(MasterTransmitParameters()) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simDeInitCalls.size(), 2);
}


} // namespace


int main() {
	TestDeinitializationResetsOnlyItsBlock();
	TestFailingBeforeHookLeavesBlockRunning();
	TestHooksRunAroundTheReset();
	TestOperationsReturnNoInitUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedBlock();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 I2S checks passed\n");
	return 0;
}
