#include <VHAL.h>
#include <Stm32F4SpiSim.h>
#include <Adapter/Port/STM32/F4/SPIAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 SPI Deinitialization(). The register model and the LL_SPI_DeInit record are in shim/Stm32F4SpiSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


SPI_TypeDef regs;
SPI_TypeDef otherRegs;


void ResetShim() {
	regs = SPI_TypeDef{};
	otherRegs = SPI_TypeDef{};
	SimSpiResetModel();
	simSpiDeInitCalls.clear();
	simSpiDeInitFails = false;
}


// Every operation that returns a status, through the contract's wrappers, as the caller reaches them.
void ExpectAllOperationsRefused(SPIAdapterF4& spi) {
	uint8 byte = 0x55;
	uint8 other = 0;
	uint8 buffer[2] = { 0, 0 };

	EXPECT(spi.Write(byte) == ResultStatus::noInit);
	EXPECT(spi.WriteArray(buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.Read<uint8>().IsErr());
	EXPECT(spi.Read<uint8>().Error() == ResultStatus::noInit);
	EXPECT(spi.ReadArray(buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.WriteRead<uint8>(byte).Error() == ResultStatus::noInit);
	EXPECT(spi.WriteReadArray(buffer, buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.WriteAsync(byte) == ResultStatus::noInit);
	EXPECT(spi.WriteArrayAsync(buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.ReadAsync(&other) == ResultStatus::noInit);
	EXPECT(spi.ReadArrayAsync(buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.WriteReadAsync(&byte, &other) == ResultStatus::noInit);
	EXPECT(spi.WriteReadArrayAsync(buffer, buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.BeginWriteBytes(buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.WaitWriteBytes(0) == ResultStatus::noInit);
	EXPECT(spi.CheckDmaBuffer(buffer, 2) == ResultStatus::noInit);
	EXPECT(spi.SetClock(1000).IsErr());
	EXPECT(spi.SetClock(1000).Error() == ResultStatus::noInit);
	EXPECT(spi.SetContinuousAsyncTxMode(true) == ResultStatus::noInit);
	EXPECT(spi.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
}


// The call resets the adapter's own instance, and only that one: the register of the other SPI keeps its value.
void TestDeinitializationResetsOwnInstanceOnly() {
	ResetShim();
	SPIAdapterF4 spi(&regs, 84000000);

	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
	otherRegs.CR1 = SPI_CR1_SPE;
	EXPECT((regs.CR1 & SPI_CR1_SPE) != 0);

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1);
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0] == &regs);
	EXPECT(regs.CR1 == 0);
	EXPECT(otherRegs.CR1 == SPI_CR1_SPE);
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the port back.
void TestOperationsRefusedUntilSetParameters() {
	ResetShim();
	SPIAdapterF4 spi(&regs, 84000000);

	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(spi);

	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
	uint8 byte = 0x55;
	EXPECT(spi.Write(byte) == ResultStatus::ok);
}


// A transfer that is running when the call comes is ended, and the cached state is that of a fresh adapter afterwards.
void TestRunningTransferIsEndedAndCachedStateReset() {
	ResetShim();
	SPIAdapterF4 spi(&regs, 84000000);

	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
	EXPECT(spi.ClockHz() != 0);

	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(spi.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(spi.ReadArrayAsync(buffer, 4) == ResultStatus::busy);

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(spi.ClockHz() == 0);

	// The receive is no longer busy: a blocking read after the new SetParameters() completes with ok.
	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
	EXPECT(spi.GetLastRxData() == 0);
	EXPECT(spi.ReadArray(buffer, 4) == ResultStatus::ok);
}


// The hooks run in order: the before-hook first, with the peripheral still on, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetShim();
	SPIAdapterF4 spi(&regs, 84000000);
	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());

	std::vector<int> order;
	std::size_t callsAtBefore = 99;
	std::size_t callsAtAfter = 99;
	spi.beforePeripheryDeinitialization = [&order, &callsAtBefore]() -> ResultStatus {
		order.push_back(1);
		callsAtBefore = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};
	spi.afterPeripheryDeinitialization = [&order, &callsAtAfter]() -> ResultStatus {
		order.push_back(3);
		callsAtAfter = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(spi.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(callsAtBefore == 0);
	EXPECT(callsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the register is kept, nothing is reset, and the port still works.
void TestFailingBeforeHookChangesNothing() {
	ResetShim();
	SPIAdapterF4 spi(&regs, 84000000);
	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
	uint32 cr1Before = regs.CR1;

	int afterCount = 0;
	spi.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	spi.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(spi.Deinitialization() == ResultStatus::busy);
	EXPECT(simSpiDeInitCalls.empty());
	EXPECT(regs.CR1 == cr1Before);
	EXPECT(afterCount == 0);

	uint8 byte = 0x55;
	EXPECT(spi.Write(byte) == ResultStatus::ok);
}


// When the LL reset returns ERROR, the call returns error, the after-hook does not run, and the port stays initialized.
void TestLlErrorLeavesStateAndAfterHookAlone() {
	ResetShim();
	SPIAdapterF4 spi(&regs, 84000000);
	EXPECT(spi.SetParameters(SPIAdapterF4::Parameters{}).IsOk());

	int afterCount = 0;
	spi.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	simSpiDeInitFails = true;
	EXPECT(spi.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);

	uint8 byte = 0x55;
	EXPECT(spi.Write(byte) == ResultStatus::ok);
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its own instance.
// After an explicit Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetShim();
	{
		SPIAdapterF4 neverInitialized(&regs, 84000000);
	}
	EXPECT(simSpiDeInitCalls.empty());

	{
		SPIAdapterF4 initialized(&regs, 84000000);
		EXPECT(initialized.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
	}
	EXPECT(simSpiDeInitCalls.size() == 1);
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0] == &regs);
	EXPECT(regs.CR1 == 0);

	simSpiDeInitCalls.clear();
	{
		SPIAdapterF4 deinitialized(&regs, 84000000);
		EXPECT(deinitialized.SetParameters(SPIAdapterF4::Parameters{}).IsOk());
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simSpiDeInitCalls.clear();
	}
	EXPECT(simSpiDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOwnInstanceOnly();
	TestOperationsRefusedUntilSetParameters();
	TestRunningTransferIsEndedAndCachedStateReset();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestLlErrorLeavesStateAndAfterHookAlone();
	TestDestructorTurnsOwnPeripheryOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiDeinitializationF4: all checks passed\n");
	return 0;
}
