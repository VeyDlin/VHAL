#include <VHAL.h>
#include <Stm32G0UsartSim.h>
#include <Adapter/Port/STM32/G0/UartAdapterG0.h>
#include <cstdio>


// Host tests of the G0 UART adapter's Deinitialization(). The register model of the two USART instances is in
// shim/Stm32G0UsartSim.h. The checks are: the USART is stopped with its interrupts off before its own reset, the reset touches
// that instance alone, a failing before-hook leaves it running, the hooks run around the reset, the operations return noInit
// until SetParameters(), and the destructor turns off only an initialized instance.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestUartAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestUartAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


const uint32 ReceiveInterruptMask = USART_CR1_RXNEIE | USART_CR1_PEIE | USART_CR1_TXEIE | USART_CR1_TCIE;


void ResetCase() {
	simUsart1 = USART_TypeDef();
	simUsart2 = USART_TypeDef();
	simLpuart1 = USART_TypeDef();
	simDeInitCalls.clear();
	simDeInitCr1AtReset = 0;
	simLpuartDeInitCalls.clear();
}


// A probe reads the state that the port keeps, which the public API does not show.
class UartProbeG0 : public UartAdapterG0 {
public:
	UartProbeG0(USART_TypeDef *uart): UartAdapterG0(uart) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// A running port: the default parameters, with the receive interrupt on for the continuous receive case.
void StartPort(UartProbeG0 &uart) {
	UartAdapterG0::Parameters parameters;
	EXPECT(uart.SetParameters(parameters) == ResultStatus::ok);
}


// Deinitialization() stops the receive interrupts before the reset, resets only USART1, and leaves USART2 alone.
void TestDeinitializationResetsOnlyItsUsart() {
	ResetCase();
	UartProbeG0 first(USART1);
	UartProbeG0 second(USART2);
	StartPort(first);
	StartPort(second);
	EXPECT(first.SetContinuousAsyncRxMode(true) == ResultStatus::ok);
	EXPECT((simUsart1.CR1 & ReceiveInterruptMask) != 0);
	uint32 secondCr1 = simUsart2.CR1;
	simDeInitCalls.clear();

	EXPECT(first.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0] == USART1);
	EXPECT_EQ(simDeInitCr1AtReset & ReceiveInterruptMask, 0);
	EXPECT_EQ(simUsart1.CR1, 0);
	EXPECT_EQ(simUsart2.CR1, secondCr1);
	EXPECT(first.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call: the USART keeps running, and no reset runs.
void TestFailingBeforeHookLeavesUsartRunning() {
	ResetCase();
	UartProbeG0 uart(USART1);
	StartPort(uart);
	uint32 cr1Before = simUsart1.CR1;
	simDeInitCalls.clear();
	uart.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitCalls.empty());
	EXPECT_EQ(simUsart1.CR1, cr1Before);
	EXPECT(uart.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs before the reset, and the after-hook runs once the USART is reset.
void TestHooksRunAroundTheReset() {
	ResetCase();
	UartProbeG0 uart(USART1);
	StartPort(uart);
	simDeInitCalls.clear();
	size_t resetsSeenByBeforeHook = 99;
	size_t resetsSeenByAfterHook = 99;
	uart.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByBeforeHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};
	uart.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByAfterHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetsSeenByBeforeHook, 0);
	EXPECT_EQ(resetsSeenByAfterHook, 1);
}


// After the call, the transfer and receive operations return noInit and touch no register. SetParameters() makes them work again.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	UartProbeG0 uart(USART1);
	StartPort(uart);
	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	simDeInitCalls.clear();

	uint8 data[1] = { 0x55 };
	EXPECT(uart.WriteArray(data, 1) == ResultStatus::noInit);
	EXPECT(uart.WriteArrayAsync(data, 1) == ResultStatus::noInit);
	EXPECT(uart.ReadArray(data, 1) == ResultStatus::noInit);
	EXPECT(uart.ReadArrayAsync(data, 1) == ResultStatus::noInit);
	EXPECT(uart.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
	EXPECT(uart.SetContinuousAsyncRxMode(false) == ResultStatus::noInit);
	EXPECT(uart.GetRxState() == ResultStatus::noInit);
	EXPECT(uart.GetTxState() == ResultStatus::noInit);
	EXPECT_EQ(simUsart1.CR1, 0);
	EXPECT(simDeInitCalls.empty());

	StartPort(uart);
	EXPECT(uart.GetRxState() == ResultStatus::ready);
	EXPECT(uart.GetTxState() == ResultStatus::ready);
}


// An LPUART1 adapter is reset through LL_LPUART_DeInit alone. The USART reset is not called, and the USART instances keep their state.
void TestLpuartDeinitializationResetsLpuartThroughItsOwnCall() {
	ResetCase();
	UartProbeG0 lpuart(LPUART1);
	UartProbeG0 usart(USART1);
	StartPort(lpuart);
	StartPort(usart);
	uint32 usartCr1Before = simUsart1.CR1;

	EXPECT(lpuart.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simLpuartDeInitCalls.size(), 1);
	EXPECT(simLpuartDeInitCalls.size() == 1 && simLpuartDeInitCalls[0] == LPUART1);
	EXPECT(simDeInitCalls.empty());
	EXPECT_EQ(simLpuart1.CR1, 0);
	EXPECT_EQ(simUsart1.CR1, usartCr1Before);
	EXPECT(lpuart.State() == IAdapter::PeripheryState::deinitialized);
}


// A USART adapter is reset through LL_USART_DeInit, and the LPUART reset is not called.
void TestUsartDeinitializationDoesNotCallTheLpuartReset() {
	ResetCase();
	UartProbeG0 usart(USART1);
	StartPort(usart);

	EXPECT(usart.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0] == USART1);
	EXPECT(simLpuartDeInitCalls.empty());
}


// The destructor turns off only an instance that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedUsart() {
	ResetCase();
	{
		UartAdapterG0 neverInitialized(USART1);
	}
	EXPECT(simDeInitCalls.empty());

	{
		UartAdapterG0 initialized(USART1);
		UartAdapterG0::Parameters parameters;
		EXPECT(initialized.SetParameters(parameters) == ResultStatus::ok);
	}
	EXPECT_EQ(simDeInitCalls.size(), 1);

	{
		UartAdapterG0 deinitialized(USART1);
		UartAdapterG0::Parameters parameters;
		EXPECT(deinitialized.SetParameters(parameters) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simDeInitCalls.size(), 2);
}


} // namespace


int main() {
	TestDeinitializationResetsOnlyItsUsart();
	TestLpuartDeinitializationResetsLpuartThroughItsOwnCall();
	TestUsartDeinitializationDoesNotCallTheLpuartReset();
	TestFailingBeforeHookLeavesUsartRunning();
	TestHooksRunAroundTheReset();
	TestOperationsReturnNoInitUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedUsart();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 UART checks passed\n");
	return 0;
}
