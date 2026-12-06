#include <VHAL.h>
#include <Stm32F1UartSim.h>
#include <Adapter/Port/STM32/F1/UARTAdapterF1.h>
#include <cstdio>


// Host tests of the F1 USART Deinitialization(). The transfers and the interrupts of the port end first, then LL_USART_DeInit
// resets its own instance through its own RCC reset bit. A second USART is never touched, and every operation that returns a
// status refuses with noInit until SetParameters() runs again.


namespace {


int failureCount = 0;


void Expect(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestUartDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The CR1 interrupt enables that a transfer sets: the receive, parity, transmit empty and transmission complete interrupts.
constexpr uint32 transferInterruptBits = USART_CR1_RXNEIE | USART_CR1_PEIE | USART_CR1_TXEIE | USART_CR1_TCIE;


void ResetCase() {
	simUsartDeInitCalls.clear();
	simUsartDeInitFails = false;
	simTransmitCompletes = true;
}


UARTAdapterF1::Parameters Configured() {
	UARTAdapterF1::Parameters parameters;
	parameters.overSampling = UARTAdapterF1::OverSampling::B16;
	return parameters;
}


// The registers of a USART that was just reset: the transmitter is empty and complete, as after LL_USART_DeInit().
USART_TypeDef ResetRegisters() {
	USART_TypeDef registers{};
	registers.SR = USART_SR_TXE | USART_SR_TC;
	return registers;
}


// Only the instance of the port is reset, and the other USART keeps its registers.
void TestDeinitializationResetsOnlyItsOwnInstance() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	USART_TypeDef otherRegisters = ResetRegisters();
	UARTAdapterF1 uart(&portRegisters);
	UARTAdapterF1 other(&otherRegisters);
	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT(other.SetParameters(Configured()) == ResultStatus::ok);
	uint32 otherCr1Before = otherRegisters.CR1;

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT(simUsartDeInitCalls.size() == 1);
	EXPECT(simUsartDeInitCalls.size() == 1 && simUsartDeInitCalls[0].instance == &portRegisters);
	EXPECT(otherRegisters.CR1 == otherCr1Before);
	EXPECT((otherRegisters.CR1 & USART_CR1_UE) != 0);
}


// The transfer interrupts are off when LL_USART_DeInit runs: the port ends its transfers before the reset.
void TestTransferInterruptsEndBeforeTheReset() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	UARTAdapterF1 uart(&portRegisters);
	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	uint8 buffer[2] = { 0, 0 };
	EXPECT(uart.ReadArrayAsync(buffer, 2) == ResultStatus::ok);
	EXPECT((portRegisters.CR1 & USART_CR1_RXNEIE) != 0);

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT(simUsartDeInitCalls.size() == 1);
	EXPECT(simUsartDeInitCalls.size() == 1 && (simUsartDeInitCalls[0].cr1AtCall & transferInterruptBits) == 0);
}


// Each operation that returns a status refuses with noInit after a deinitialization.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	UARTAdapterF1 uart(&portRegisters);
	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	uint8 buffer[1] = { 0 };

	EXPECT(uart.WriteArray(buffer, 1) == ResultStatus::noInit);
	EXPECT(uart.ReadArray(buffer, 1) == ResultStatus::noInit);
	EXPECT(uart.Read<uint8>().Error() == ResultStatus::noInit);
	EXPECT(uart.WriteArrayAsync(buffer, 1) == ResultStatus::noInit);
	EXPECT(uart.ReadArrayAsync(buffer, 1) == ResultStatus::noInit);
	EXPECT(uart.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
}


// SetParameters() after a deinitialization configures the USART again, and the operations work.
void TestSetParametersAfterDeinitializationWorks() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	UARTAdapterF1 uart(&portRegisters);
	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT(uart.Deinitialization() == ResultStatus::ok);

	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT((portRegisters.CR1 & USART_CR1_UE) != 0);
	uint8 buffer[1] = { 0x55 };
	EXPECT(uart.WriteArray(buffer, 1) == ResultStatus::ok);
}


// A failing before-hook changes nothing: no reset, no after-hook, and the port still works.
void TestBeforeHookFailureChangesNothing() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	UARTAdapterF1 uart(&portRegisters);
	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	int afterCalls = 0;
	uart.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	uart.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::error);
	EXPECT(simUsartDeInitCalls.empty());
	EXPECT(afterCalls == 0);
	uint8 buffer[1] = { 0x55 };
	EXPECT(uart.WriteArray(buffer, 1) == ResultStatus::ok);
}


// The hooks run in order: before, then the reset, then after.
void TestHooksRunInOrder() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	UARTAdapterF1 uart(&portRegisters);
	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	size_t resetsSeenByBefore = 99;
	size_t resetsSeenByAfter = 99;
	uart.beforePeripheryDeinitialization = [&resetsSeenByBefore]() -> ResultStatus {
		resetsSeenByBefore = simUsartDeInitCalls.size();
		return ResultStatus::ok;
	};
	uart.afterPeripheryDeinitialization = [&resetsSeenByAfter]() -> ResultStatus {
		resetsSeenByAfter = simUsartDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT(resetsSeenByBefore == 0);
	EXPECT(resetsSeenByAfter == 1);
}


// A failing LL_USART_DeInit returns error, runs no after-hook, and leaves the port initialized, so it still works.
void TestResetFailureKeepsThePortInitialized() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	UARTAdapterF1 uart(&portRegisters);
	EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	int afterCalls = 0;
	uart.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};
	simUsartDeInitFails = true;

	EXPECT(uart.Deinitialization() == ResultStatus::error);
	EXPECT(afterCalls == 0);
	uint8 buffer[1] = { 0x55 };
	EXPECT(uart.WriteArray(buffer, 1) == ResultStatus::ok);
	simUsartDeInitFails = false;
}


// An initialized port is turned off by its destructor.
void TestDestructorTurnsInitializedPortOff() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	{
		UARTAdapterF1 uart(&portRegisters);
		EXPECT(uart.SetParameters(Configured()) == ResultStatus::ok);
	}
	EXPECT(simUsartDeInitCalls.size() == 1);
	EXPECT(simUsartDeInitCalls.size() == 1 && simUsartDeInitCalls[0].instance == &portRegisters);
}


// A port that was never configured has no instance to turn off, so its destructor calls nothing.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	USART_TypeDef portRegisters = ResetRegisters();
	{
		UARTAdapterF1 uart(&portRegisters);
	}
	EXPECT(simUsartDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOnlyItsOwnInstance();
	TestTransferInterruptsEndBeforeTheReset();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorks();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestResetFailureKeepsThePortInitialized();
	TestDestructorTurnsInitializedPortOff();
	TestNeverInitializedDestructorDoesNothing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestUartDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestUartDeinitializationF1: all checks passed\n");
	return 0;
}
