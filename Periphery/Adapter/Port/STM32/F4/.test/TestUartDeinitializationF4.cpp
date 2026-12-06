#include <VHAL.h>
#include <Stm32F4UartSim.h>
#include <Adapter/Port/STM32/F4/UARTAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 UART Deinitialization(). The register model and the LL_USART_DeInit record are in shim/Stm32F4UartSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestUartDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


USART_TypeDef regs;
USART_TypeDef otherRegs;


// The transmitter starts empty and complete, as after the reset of the USART.
void ResetShim() {
	regs = USART_TypeDef{};
	otherRegs = USART_TypeDef{};
	regs.SR = USART_SR_TXE | USART_SR_TC;
	otherRegs.SR = USART_SR_TXE | USART_SR_TC;
	simUsartDeInitCalls.clear();
	simUsartDeInitFails = false;
}


// Every operation that returns a status, through the contract's wrappers, as the caller reaches them.
void ExpectAllOperationsRefused(UARTAdapterF4& uart) {
	uint8 byte = 0x55;
	uint8 buffer[2] = { 0, 0 };

	EXPECT(uart.Write(byte) == ResultStatus::noInit);
	EXPECT(uart.WriteArray(buffer, 2) == ResultStatus::noInit);
	EXPECT(uart.WriteString("a") == ResultStatus::noInit);
	EXPECT(uart.ReadArray(buffer, 2) == ResultStatus::noInit);
	EXPECT(uart.Read<uint8>().IsErr());
	EXPECT(uart.Read<uint8>().Error() == ResultStatus::noInit);
	EXPECT(uart.WriteAsync(byte) == ResultStatus::noInit);
	EXPECT(uart.WriteArrayAsync(buffer, 2) == ResultStatus::noInit);
	EXPECT(uart.WriteStringAsync("a") == ResultStatus::noInit);
	EXPECT(uart.ReadArrayAsync(buffer, 2) == ResultStatus::noInit);
	EXPECT(uart.ReadAsync(byte) == ResultStatus::noInit);
	EXPECT(uart.SetContinuousAsyncTxMode(true) == ResultStatus::noInit);
	EXPECT(uart.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
	EXPECT(uart.GetRxState() == ResultStatus::noInit);
	EXPECT(uart.GetTxState() == ResultStatus::noInit);
}


// The call resets the adapter's own instance, and only that one: the register of the other USART keeps its value.
void TestDeinitializationResetsOwnInstanceOnly() {
	ResetShim();
	UARTAdapterF4 uart(&regs);

	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);
	otherRegs.CR1 = USART_CR1_UE | USART_CR1_TE;
	EXPECT((regs.CR1 & USART_CR1_UE) != 0);

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT(simUsartDeInitCalls.size() == 1);
	EXPECT(simUsartDeInitCalls.size() == 1 && simUsartDeInitCalls[0] == &regs);
	EXPECT(regs.CR1 == 0);
	EXPECT(otherRegs.CR1 == (USART_CR1_UE | USART_CR1_TE));
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the port back.
void TestOperationsRefusedUntilSetParameters() {
	ResetShim();
	UARTAdapterF4 uart(&regs);

	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(uart);

	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);
	uint8 byte = 0x55;
	EXPECT(uart.Write(byte) == ResultStatus::ok);
	EXPECT(uart.GetTxState() == ResultStatus::ready);
}


// A transfer that is running when the call comes is ended: the receive state is ready again and the counters start at zero.
void TestRunningTransferIsEndedAndCountersReset() {
	ResetShim();
	UARTAdapterF4 uart(&regs);

	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);
	uint8 buffer[4] = { 0, 0, 0, 0 };
	EXPECT(uart.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(uart.GetRxState() == ResultStatus::busy);

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);

	EXPECT(uart.GetRxState() == ResultStatus::ready);
	EXPECT(uart.GetTxState() == ResultStatus::ready);
	EXPECT(uart.GetRxDataCounter() == 0);
	EXPECT(uart.GetTxDataCounter() == 0);
}


// The hooks run in order: the before-hook first, with the peripheral still on, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetShim();
	UARTAdapterF4 uart(&regs);
	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);

	std::vector<int> order;
	std::size_t callsAtBefore = 99;
	std::size_t callsAtAfter = 99;
	uart.beforePeripheryDeinitialization = [&order, &callsAtBefore]() -> ResultStatus {
		order.push_back(1);
		callsAtBefore = simUsartDeInitCalls.size();
		return ResultStatus::ok;
	};
	uart.afterPeripheryDeinitialization = [&order, &callsAtAfter]() -> ResultStatus {
		order.push_back(3);
		callsAtAfter = simUsartDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(callsAtBefore == 0);
	EXPECT(callsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the register is kept, nothing is reset, and the port still works.
void TestFailingBeforeHookChangesNothing() {
	ResetShim();
	UARTAdapterF4 uart(&regs);
	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);
	uint32 cr1Before = regs.CR1;

	int afterCount = 0;
	uart.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	uart.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::busy);
	EXPECT(simUsartDeInitCalls.empty());
	EXPECT(regs.CR1 == cr1Before);
	EXPECT(afterCount == 0);

	uint8 byte = 0x55;
	EXPECT(uart.Write(byte) == ResultStatus::ok);
}


// When the LL reset returns ERROR, the call returns error, the after-hook does not run, and the port stays initialized.
void TestLlErrorLeavesStateAndAfterHookAlone() {
	ResetShim();
	UARTAdapterF4 uart(&regs);
	EXPECT(uart.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);

	int afterCount = 0;
	uart.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	simUsartDeInitFails = true;
	EXPECT(uart.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);

	uint8 byte = 0x55;
	EXPECT(uart.Write(byte) == ResultStatus::ok);
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its own instance.
// After an explicit Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetShim();
	{
		UARTAdapterF4 neverInitialized(&regs);
	}
	EXPECT(simUsartDeInitCalls.empty());

	{
		UARTAdapterF4 initialized(&regs);
		EXPECT(initialized.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);
	}
	EXPECT(simUsartDeInitCalls.size() == 1);
	EXPECT(simUsartDeInitCalls.size() == 1 && simUsartDeInitCalls[0] == &regs);
	EXPECT(regs.CR1 == 0);

	simUsartDeInitCalls.clear();
	{
		UARTAdapterF4 deinitialized(&regs);
		EXPECT(deinitialized.SetParameters(UARTAdapterF4::Parameters{}) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simUsartDeInitCalls.clear();
	}
	EXPECT(simUsartDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOwnInstanceOnly();
	TestOperationsRefusedUntilSetParameters();
	TestRunningTransferIsEndedAndCountersReset();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestLlErrorLeavesStateAndAfterHookAlone();
	TestDestructorTurnsOwnPeripheryOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestUartDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestUartDeinitializationF4: all checks passed\n");
	return 0;
}
