#include <VHAL.h>
#include <Stm32F1I2sSim.h>
#include <Adapter/Port/STM32/F1/I2SAdapterF1.h>
#include <cstdio>


// Host tests of the F1 I2S Deinitialization(). The transfers end first, then LL_I2S_DeInit resets the SPI block of this I2S
// instance through its own RCC reset bit. The other SPI block is never touched. A block that is enabled in SPI mode belongs to
// the SPI adapter, so it is refused with busy. Every operation that returns a status refuses with noInit until SetParameters()
// runs again.


namespace {


using Adapter = I2SAdapterF1;


int failureCount = 0;


void Expect(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2sDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The CR2 interrupt enables that a transfer sets: the transmit empty, the receive and the error interrupts.
constexpr uint32 transferInterruptBits = SPI_CR2_TXEIE | SPI_CR2_RXNEIE | SPI_CR2_ERRIE;


// The clock of the high-density part, the highest SYSCLK the F1 has.
constexpr uint32 maxClockHz = 72000000;


void ResetCase() {
	simSpi1 = SPI_TypeDef{};
	simSpi2 = SPI_TypeDef{};
	simSpi3 = SPI_TypeDef{};
	SimI2sResetModel();
	simSpiDeInitCalls.clear();
	simSpiDeInitFails = false;
}


// A slave transmitter needs no bus clock, so the clock argument is not used by the checks that start a transfer.
Adapter::Parameters SlaveTx() {
	Adapter::Parameters parameters;
	parameters.mode = Adapter::Mode::Slave;
	parameters.direction = Adapter::Direction::Tx;
	parameters.standard = Adapter::Standard::Philips;
	parameters.dataFormat = Adapter::DataFormat::B16;
	return parameters;
}


Adapter::Parameters MasterTx() {
	Adapter::Parameters parameters;
	parameters.mode = Adapter::Mode::Master;
	parameters.direction = Adapter::Direction::Tx;
	parameters.standard = Adapter::Standard::Philips;
	parameters.dataFormat = Adapter::DataFormat::B16;
	parameters.sampleRateHz = 48000;
	parameters.mclkOutput = true;
	return parameters;
}


// Only the SPI block of this I2S is reset, and the other block keeps its registers.
void TestDeinitializationResetsOnlyItsOwnBlock() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(MasterTx()) == ResultStatus::ok);
	simSpi3.CR1 = 0x40;

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0].instance == &simSpi2);
	EXPECT(simSpi3.CR1 == 0x40);
}


// The transfer interrupts are off when the reset runs: the transfer ends before the block is reset.
void TestRunningTransferEndsBeforeTheReset() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(SlaveTx()) == ResultStatus::ok);
	uint16 buffer[4] = { 0x0001, 0x0002, 0x0003, 0x0004 };
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::ok);
	EXPECT((simSpi2.CR2 & transferInterruptBits) != 0);

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1 && (simSpiDeInitCalls[0].cr2AtCall & transferInterruptBits) == 0);
}


// Each operation that returns a status refuses with noInit after a deinitialization.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(MasterTx()) == ResultStatus::ok);
	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	uint16 buffer[2] = { 0, 0 };

	EXPECT(i2s.Transmit(buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.Receive(buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitReceive(buffer, buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitAsync(buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.ReceiveAsync(buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitReceiveAsync(buffer, buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitCircular(buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.ReceiveCircular(buffer, 1) == ResultStatus::noInit);
	EXPECT(i2s.StopTransmit() == ResultStatus::noInit);
	EXPECT(i2s.StopReceive() == ResultStatus::noInit);
}


// SetParameters() after a deinitialization configures the I2S again, and an asynchronous transfer starts.
void TestSetParametersAfterDeinitializationWorks() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(SlaveTx()) == ResultStatus::ok);
	EXPECT(i2s.Deinitialization() == ResultStatus::ok);

	EXPECT(i2s.SetParameters(SlaveTx()) == ResultStatus::ok);
	uint16 buffer[4] = { 0x0001, 0x0002, 0x0003, 0x0004 };
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::ok);
}


// A block that is enabled in SPI mode belongs to the SPI adapter: it is refused with busy before the hooks run, and it is left
// alone. Once SPI mode is off again the I2S is deinitialized.
void TestSpiModeBlockIsRefusedWithBusy() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(MasterTx()) == ResultStatus::ok);
	int beforeCalls = 0;
	i2s.beforePeripheryDeinitialization = [&beforeCalls]() -> ResultStatus {
		beforeCalls++;
		return ResultStatus::ok;
	};
	simSpi2.I2SCFGR &= ~static_cast<uint32>(SPI_I2SCFGR_I2SMOD);
	simSpi2.CR1 |= SPI_CR1_SPE;

	EXPECT(i2s.Deinitialization() == ResultStatus::busy);
	EXPECT(beforeCalls == 0);
	EXPECT(simSpiDeInitCalls.empty());

	simSpi2.CR1 &= ~SPI_CR1_SPE;
	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1);
}


// An I2S that was never given a block has nothing to reset: the call returns notReady and changes nothing.
void TestWithoutBlockReturnsNotReady() {
	ResetCase();
	Adapter i2s;
	EXPECT(i2s.Deinitialization() == ResultStatus::notReady);
	EXPECT(simSpiDeInitCalls.empty());
}


// A failing before-hook changes nothing: no reset, no after-hook, and the I2S still works.
void TestBeforeHookFailureChangesNothing() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(SlaveTx()) == ResultStatus::ok);
	int afterCalls = 0;
	i2s.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	i2s.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(i2s.Deinitialization() == ResultStatus::error);
	EXPECT(simSpiDeInitCalls.empty());
	EXPECT(afterCalls == 0);
	uint16 buffer[4] = { 0x0001, 0x0002, 0x0003, 0x0004 };
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::ok);
}


// The hooks run in order: before, then the reset, then after.
void TestHooksRunInOrder() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(SlaveTx()) == ResultStatus::ok);
	size_t resetsSeenByBefore = 99;
	size_t resetsSeenByAfter = 99;
	i2s.beforePeripheryDeinitialization = [&resetsSeenByBefore]() -> ResultStatus {
		resetsSeenByBefore = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};
	i2s.afterPeripheryDeinitialization = [&resetsSeenByAfter]() -> ResultStatus {
		resetsSeenByAfter = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(resetsSeenByBefore == 0);
	EXPECT(resetsSeenByAfter == 1);
}


// A failing reset returns error, runs no after-hook, and leaves the I2S initialized, so it still works.
void TestResetFailureKeepsTheI2sInitialized() {
	ResetCase();
	Adapter i2s(SPI2, maxClockHz);
	EXPECT(i2s.SetParameters(SlaveTx()) == ResultStatus::ok);
	int afterCalls = 0;
	i2s.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};
	simSpiDeInitFails = true;

	EXPECT(i2s.Deinitialization() == ResultStatus::error);
	EXPECT(afterCalls == 0);
	uint16 buffer[4] = { 0x0001, 0x0002, 0x0003, 0x0004 };
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::ok);
	simSpiDeInitFails = false;
}


// An initialized I2S is turned off by its destructor.
void TestDestructorTurnsInitializedI2sOff() {
	ResetCase();
	{
		Adapter i2s(SPI2, maxClockHz);
		EXPECT(i2s.SetParameters(MasterTx()) == ResultStatus::ok);
	}
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0].instance == &simSpi2);
}


// An I2S that was never configured has nothing to turn off, so its destructor calls nothing.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	{
		Adapter i2s(SPI2, maxClockHz);
	}
	EXPECT(simSpiDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOnlyItsOwnBlock();
	TestRunningTransferEndsBeforeTheReset();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorks();
	TestSpiModeBlockIsRefusedWithBusy();
	TestWithoutBlockReturnsNotReady();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestResetFailureKeepsTheI2sInitialized();
	TestDestructorTurnsInitializedI2sOff();
	TestNeverInitializedDestructorDoesNothing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2sDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2sDeinitializationF1: all checks passed\n");
	return 0;
}
