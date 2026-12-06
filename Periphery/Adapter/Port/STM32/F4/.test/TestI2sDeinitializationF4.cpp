#include <VHAL.h>
#include <Stm32F4I2sSim.h>
#include <Adapter/Port/STM32/F4/I2SAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 I2S Deinitialization(). The block is the SPI instance SPI2, which the shim keeps as a real register block
// (simSpi2Instance). The register model and the LL_SPI_DeInit record are in shim/Stm32F4SpiSim.h and shim/Stm32F4I2sSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2sDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


SPI_TypeDef otherRegs;


void ResetShim() {
	simSpi2Instance = SPI_TypeDef{};
	otherRegs = SPI_TypeDef{};
	SimSpiResetModel();
	simSpiDeInitCalls.clear();
	simSpiDeInitFails = false;
}


I2SAdapterF4::Parameters SlaveParameters() {
	I2SAdapterF4::Parameters parameters;
	parameters.mode = I2SAdapterF4::Mode::Slave;
	return parameters;
}


// Every operation that returns a status returns noInit, including the stops that the port reaches without a transfer.
void ExpectAllOperationsRefused(I2SAdapterF4& i2s) {
	uint16 word[1] = { 0x1234 };
	uint16 other[1] = { 0 };

	EXPECT(i2s.Transmit(word, 1) == ResultStatus::noInit);
	EXPECT(i2s.Receive(other, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitReceive(word, other, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitAsync(word, 1) == ResultStatus::noInit);
	EXPECT(i2s.ReceiveAsync(other, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitReceiveAsync(word, other, 1) == ResultStatus::noInit);
	EXPECT(i2s.TransmitCircular(word, 4) == ResultStatus::noInit);
	EXPECT(i2s.ReceiveCircular(other, 4) == ResultStatus::noInit);
	EXPECT(i2s.StopTransmit() == ResultStatus::noInit);
	EXPECT(i2s.StopReceive() == ResultStatus::noInit);
}


// The call resets the block's own instance, and only that one: the register of the other SPI keeps its value.
void TestDeinitializationResetsOwnInstanceOnly() {
	ResetShim();
	I2SAdapterF4 i2s(SPI2);

	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);
	EXPECT((simSpi2Instance.CR1 & SPI_CR1_SPE) != 0);
	otherRegs.CR1 = SPI_CR1_SPE;

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(simSpiDeInitCalls.size() == 1);
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0] == &simSpi2Instance);
	EXPECT(simSpi2Instance.CR1 == 0);
	EXPECT(otherRegs.CR1 == SPI_CR1_SPE);
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the block back.
void TestOperationsRefusedUntilSetParameters() {
	ResetShim();
	I2SAdapterF4 i2s(SPI2);

	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);
	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(i2s);

	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);
	simSpi2Instance.SR = SPI_SR_TXE;
	uint16 word[1] = { 0x1234 };
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::ok);
}


// A transfer that is running when the call comes is ended, so the transmitter is free again after the next SetParameters().
void TestRunningTransferIsEnded() {
	ResetShim();
	I2SAdapterF4 i2s(SPI2);
	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);

	// Four words: a 16-bit frame is two words, and an async transfer must hold whole frames for the left and right channels.
	uint16 word[4] = { 0x1234, 0x1234, 0x1234, 0x1234 };
	EXPECT(i2s.TransmitAsync(word, 4) == ResultStatus::ok);
	EXPECT(i2s.TransmitAsync(word, 4) == ResultStatus::busy);

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);
	EXPECT(i2s.TransmitAsync(word, 4) == ResultStatus::ok);
}


// The hooks run in order: the before-hook first, with the peripheral still on, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetShim();
	I2SAdapterF4 i2s(SPI2);
	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);

	std::vector<int> order;
	std::size_t callsAtBefore = 99;
	std::size_t callsAtAfter = 99;
	i2s.beforePeripheryDeinitialization = [&order, &callsAtBefore]() -> ResultStatus {
		order.push_back(1);
		callsAtBefore = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};
	i2s.afterPeripheryDeinitialization = [&order, &callsAtAfter]() -> ResultStatus {
		order.push_back(3);
		callsAtAfter = simSpiDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(i2s.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(callsAtBefore == 0);
	EXPECT(callsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the register is kept, nothing is reset, and the block still works.
void TestFailingBeforeHookChangesNothing() {
	ResetShim();
	I2SAdapterF4 i2s(SPI2);
	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);
	uint32 cr1Before = simSpi2Instance.CR1;

	int afterCount = 0;
	i2s.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	i2s.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(i2s.Deinitialization() == ResultStatus::busy);
	EXPECT(simSpiDeInitCalls.empty());
	EXPECT(simSpi2Instance.CR1 == cr1Before);
	EXPECT(afterCount == 0);

	simSpi2Instance.SR = SPI_SR_TXE;
	uint16 word[1] = { 0x1234 };
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::ok);
}


// When the LL reset returns ERROR, the call returns error, the after-hook does not run, and the block stays initialized.
void TestLlErrorLeavesStateAndAfterHookAlone() {
	ResetShim();
	I2SAdapterF4 i2s(SPI2);
	EXPECT(i2s.SetParameters(SlaveParameters()) == ResultStatus::ok);

	int afterCount = 0;
	i2s.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	simSpiDeInitFails = true;
	EXPECT(i2s.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);

	simSpi2Instance.SR = SPI_SR_TXE;
	uint16 word[1] = { 0x1234 };
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::ok);
}


// A block that was never given a handle has nothing to reset: the call returns notReady and resets nothing.
void TestNeverConfiguredBlockResetsNothing() {
	ResetShim();
	I2SAdapterF4 i2s;
	EXPECT(i2s.Deinitialization() == ResultStatus::notReady);
	EXPECT(simSpiDeInitCalls.empty());
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its own instance.
// After an explicit Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetShim();
	{
		I2SAdapterF4 neverInitialized(SPI2);
	}
	EXPECT(simSpiDeInitCalls.empty());

	{
		I2SAdapterF4 initialized(SPI2);
		EXPECT(initialized.SetParameters(SlaveParameters()) == ResultStatus::ok);
	}
	EXPECT(simSpiDeInitCalls.size() == 1);
	EXPECT(simSpiDeInitCalls.size() == 1 && simSpiDeInitCalls[0] == &simSpi2Instance);
	EXPECT(simSpi2Instance.CR1 == 0);

	simSpiDeInitCalls.clear();
	{
		I2SAdapterF4 deinitialized(SPI2);
		EXPECT(deinitialized.SetParameters(SlaveParameters()) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simSpiDeInitCalls.clear();
	}
	EXPECT(simSpiDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOwnInstanceOnly();
	TestOperationsRefusedUntilSetParameters();
	TestRunningTransferIsEnded();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestLlErrorLeavesStateAndAfterHookAlone();
	TestNeverConfiguredBlockResetsNothing();
	TestDestructorTurnsOwnPeripheryOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2sDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2sDeinitializationF4: all checks passed\n");
	return 0;
}
