#include <VHAL.h>
#include <Stm32F1SpiSim.h>
#include <Adapter/Port/STM32/F1/SPIAdapterF1.h>
#include <cstdio>


// Host tests of the F1 SPI Deinitialization(). The frame stream ends in both directions, then LL_SPI_DeInit resets its own
// instance through its own RCC reset bit. The other SPI is never touched, and a block that the I2S adapter owns (I2SMOD set) is
// refused with busy, as Initialization() refuses it. Every operation that returns a status refuses with noInit until
// SetParameters() runs again.


namespace {


int failureCount = 0;


void Expect(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The CR2 interrupt enables that a transfer sets: the receive, the transmit empty and the error interrupts.
constexpr uint32 transferInterruptBits = SPI_CR2_RXNEIE | SPI_CR2_TXEIE | SPI_CR2_ERRIE;


void ResetCase() {
	simSpiDeInitCalls.clear();
	simSpiDeInitFails = false;
}


SPIAdapterF1::Parameters Configured() {
	SPIAdapterF1::Parameters parameters;
	parameters.maxSpeedHz = 1'000'000;
	return parameters;
}


// Only the instance of the port is reset, and the other SPI keeps its registers.
void TestDeinitializationResetsOnlyItsOwnInstance() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPI_TypeDef otherRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	SPIAdapterF1 other(&otherRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	EXPECT(other.SetParameters(Configured()).IsOk());
	uint32 otherCr1Before = otherRegisters.CR1;

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0].instance == &portRegisters);
	EXPECT(otherRegisters.CR1 == otherCr1Before);
	EXPECT((otherRegisters.CR1 & SPI_CR1_SPE) != 0);
}


// The transfer interrupts are off when LL_SPI_DeInit runs: the port ends its frame stream before the reset.
void TestTransferInterruptsEndBeforeTheReset() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	uint8 buffer[2] = { 0, 0 };
	EXPECT(spi.ReadArrayAsync(buffer, 2) == ResultStatus::ok);
	EXPECT((portRegisters.CR2 & SPI_CR2_RXNEIE) != 0);

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1 && (simSpiDeInitCalls[0].cr2AtCall & transferInterruptBits) == 0);
}


// Each operation that returns a status refuses with noInit after a deinitialization.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	uint8 buffer[1] = { 0 };

	EXPECT(spi.WriteArray(buffer, 1) == ResultStatus::noInit);
	EXPECT(spi.ReadArray(buffer, 1) == ResultStatus::noInit);
	EXPECT(spi.WriteArrayAsync(buffer, 1) == ResultStatus::noInit);
	EXPECT(spi.ReadArrayAsync(buffer, 1) == ResultStatus::noInit);
}


// SetParameters() after a deinitialization configures the SPI again, and the operations work.
void TestSetParametersAfterDeinitializationWorks() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	EXPECT(spi.Deinitialization() == ResultStatus::ok);

	EXPECT(spi.SetParameters(Configured()).IsOk());
	EXPECT((portRegisters.CR1 & SPI_CR1_SPE) != 0);
	uint8 buffer[1] = { 0x55 };
	EXPECT(spi.WriteArray(buffer, 1) == ResultStatus::ok);
}


// The block of the I2S adapter is refused with busy before anything runs: no hook, no reset, and the SPI stays initialized.
void TestI2sOwnedBlockIsRefusedWithBusy() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	int beforeCalls = 0;
	spi.beforePeripheryDeinitialization = [&beforeCalls]() -> ResultStatus {
		beforeCalls++;
		return ResultStatus::ok;
	};
	portRegisters.I2SCFGR |= SPI_I2SCFGR_I2SMOD;

	EXPECT(spi.Deinitialization() == ResultStatus::busy);
	EXPECT(beforeCalls == 0);
	EXPECT(simSpiDeInitCalls.empty());
	portRegisters.I2SCFGR &= ~SPI_I2SCFGR_I2SMOD;
	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1);
}


// A failing before-hook changes nothing: no reset, no after-hook, and the SPI still works.
void TestBeforeHookFailureChangesNothing() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	int afterCalls = 0;
	spi.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	spi.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(spi.Deinitialization() == ResultStatus::error);
	EXPECT(simSpiDeInitCalls.empty());
	EXPECT(afterCalls == 0);
	uint8 buffer[1] = { 0x55 };
	EXPECT(spi.WriteArray(buffer, 1) == ResultStatus::ok);
}


// The hooks run in order: before, then the reset, then after.
void TestHooksRunInOrder() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	size_t resetsSeenByBefore = 99;
	size_t resetsSeenByAfter = 99;
	spi.beforePeripheryDeinitialization = [&resetsSeenByBefore]() -> ResultStatus {
		resetsSeenByBefore = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};
	spi.afterPeripheryDeinitialization = [&resetsSeenByAfter]() -> ResultStatus {
		resetsSeenByAfter = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(resetsSeenByBefore == 0);
	EXPECT(resetsSeenByAfter == 1);
}


// A failing LL_SPI_DeInit returns error, runs no after-hook, and leaves the SPI initialized, so it still works.
void TestResetFailureKeepsThePortInitialized() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	SPIAdapterF1 spi(&portRegisters, 36'000'000);
	EXPECT(spi.SetParameters(Configured()).IsOk());
	int afterCalls = 0;
	spi.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};
	simSpiDeInitFails = true;

	EXPECT(spi.Deinitialization() == ResultStatus::error);
	EXPECT(afterCalls == 0);
	uint8 buffer[1] = { 0x55 };
	EXPECT(spi.WriteArray(buffer, 1) == ResultStatus::ok);
	simSpiDeInitFails = false;
}


// An initialized port is turned off by its destructor.
void TestDestructorTurnsInitializedPortOff() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	{
		SPIAdapterF1 spi(&portRegisters, 36'000'000);
		EXPECT(spi.SetParameters(Configured()).IsOk());
	}
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0].instance == &portRegisters);
}


// A port that was never configured has no instance to turn off, so its destructor calls nothing.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	SPI_TypeDef portRegisters{};
	{
		SPIAdapterF1 spi(&portRegisters, 36'000'000);
	}
	EXPECT(simSpiDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOnlyItsOwnInstance();
	TestTransferInterruptsEndBeforeTheReset();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorks();
	TestI2sOwnedBlockIsRefusedWithBusy();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestResetFailureKeepsThePortInitialized();
	TestDestructorTurnsInitializedPortOff();
	TestNeverInitializedDestructorDoesNothing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiDeinitializationF1: all checks passed\n");
	return 0;
}
