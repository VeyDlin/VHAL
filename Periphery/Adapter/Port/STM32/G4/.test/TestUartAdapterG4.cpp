#include <VHAL.h>
#include <Stm32G4UartSim.h>
#include <Adapter/Port/STM32/G4/UARTAdapterG4.h>
#include <cstdio>


// Host tests of the G4 UART adapter's Deinitialization(): the instance is reset alone, an LPUART uses LL_LPUART_DeInit(), an
// instance that the vendor refuses keeps the adapter initialized, an in-flight transfer is aborted, the hooks run in order, the
// refusals return noInit, and the destructor resets an initialized instance only.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestUartAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestUartAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class UartStateProbe: public UARTAdapterG4 {
public:
	UartStateProbe(USART_TypeDef *uart): UARTAdapterG4(uart) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


void ResetSimulation() {
	SimResetInstance(&simUsart1);
	SimResetInstance(&simUsart2);
	SimResetInstance(&simLpuart1);
	SimResetInstance(&simUnknownUsart);
	simDeInitCalls.clear();
	simTransmitCompletes = true;
}


UARTAdapterG4::Parameters DefaultParameters() {
	return UARTAdapterG4::Parameters();
}


// The reset clears the instance it was given, and no other instance. The neighbour keeps its configuration.
void TestDeinitializationResetsOnlyOwnInstance() {
	ResetSimulation();
	UartStateProbe uart(USART1);
	UartStateProbe neighbour(USART2);
	EXPECT(neighbour.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	uint32 neighbourCr1 = simUsart2.CR1;
	uint32 neighbourBrr = simUsart2.BRR;
	simDeInitCalls.clear();

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simUsart1.CR1, 0);
	EXPECT_EQ(simUsart1.BRR, 0);
	EXPECT_EQ(simUsart2.CR1, neighbourCr1);
	EXPECT_EQ(simUsart2.BRR, neighbourBrr);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0].instance == USART1 && !simDeInitCalls[0].lpuart);
	EXPECT(uart.State() == IAdapter::PeripheryState::deinitialized);
}


// LPUART1 is reset through its own LL function, and the USART function is not called for it.
void TestLpuartUsesLpuartReset() {
	ResetSimulation();
	UartStateProbe lpuart(LPUART1);
	EXPECT(lpuart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	simDeInitCalls.clear();

	EXPECT(lpuart.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0].instance == LPUART1 && simDeInitCalls[0].lpuart);
	EXPECT_EQ(simLpuart1.CR1, 0);
	EXPECT(lpuart.State() == IAdapter::PeripheryState::deinitialized);
}


// The vendor refuses an instance it does not know. The call returns error, the state stays initialized, and the after-hook
// does not run.
void TestRefusedInstanceReturnsErrorAndKeepsState() {
	ResetSimulation();
	UartStateProbe uart(&simUnknownUsart);
	EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	int afterCount = 0;
	uart.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(uart.State() == IAdapter::PeripheryState::initialized);
	EXPECT(simUnknownUsart.CR1 & USART_CR1_UE);
}


// After Deinitialization() the operations that return a status refuse with noInit. SetParameters() brings the port back.
void TestOperationsRefuseThenWorkAfterSetParameters() {
	ResetSimulation();
	UartStateProbe uart(USART1);
	EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(uart.Deinitialization() == ResultStatus::ok);

	EXPECT(uart.GetRxState() == ResultStatus::noInit);
	EXPECT(uart.GetTxState() == ResultStatus::noInit);
	EXPECT(uart.Write(static_cast<uint8>(0x55)) == ResultStatus::noInit);
	EXPECT(uart.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
	EXPECT(simUsart1.CR1 == 0);

	EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(uart.State() == IAdapter::PeripheryState::initialized);
	EXPECT(uart.GetRxState() == ResultStatus::ready);
}


// A failing before-hook stops the call with its status, and nothing is changed. A failing after-hook returns its status, runs
// last, and sees the state already deinitialized.
void TestHookOrderAndFailingHooks() {
	ResetSimulation();
	UartStateProbe uart(USART1);
	EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	uint32 configuredCr1 = simUsart1.CR1;
	simDeInitCalls.clear();
	int afterCount = 0;
	uart.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::busy; };
	uart.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(uart.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitCalls.empty());
	EXPECT_EQ(simUsart1.CR1, configuredCr1);
	EXPECT_EQ(afterCount, 0);
	EXPECT(uart.State() == IAdapter::PeripheryState::initialized);

	uart.beforePeripheryDeinitialization = nullptr;
	IAdapter::PeripheryState stateInAfterHook = IAdapter::PeripheryState::notInitialized;
	uart.afterPeripheryDeinitialization = [&uart, &stateInAfterHook] () -> ResultStatus {
		stateInAfterHook = uart.State();
		return ResultStatus::error;
	};
	EXPECT(uart.Deinitialization() == ResultStatus::error);
	EXPECT(stateInAfterHook == IAdapter::PeripheryState::deinitialized);
	EXPECT(uart.State() == IAdapter::PeripheryState::deinitialized);
}


// A receive that is in flight when the port is deinitialized is aborted: after SetParameters() the receiver is ready, not busy.
void TestDeinitializationAbortsReceiveInFlight() {
	ResetSimulation();
	UartStateProbe uart(USART1);
	EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	uint8 buffer[4] = {};
	EXPECT(uart.ReadArrayAsync(buffer, 4) == ResultStatus::ok);
	EXPECT(uart.GetRxState() == ResultStatus::busy);

	EXPECT(uart.Deinitialization() == ResultStatus::ok);
	EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
	EXPECT(uart.GetRxState() == ResultStatus::ready);
}


// The destructor of an initialized adapter resets its instance, and the destructor of a never-initialized one resets nothing.
void TestDestructorResetsOnlyInitializedInstance() {
	ResetSimulation();
	{
		UARTAdapterG4 uart(USART1);
		EXPECT(uart.SetParameters(DefaultParameters()) == ResultStatus::ok);
		simDeInitCalls.clear();
	}
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT_EQ(simUsart1.CR1, 0);

	simDeInitCalls.clear();
	{
		UARTAdapterG4 never(USART2);
	}
	EXPECT(simDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOnlyOwnInstance();
	TestLpuartUsesLpuartReset();
	TestRefusedInstanceReturnsErrorAndKeepsState();
	TestOperationsRefuseThenWorkAfterSetParameters();
	TestHookOrderAndFailingHooks();
	TestDeinitializationAbortsReceiveInFlight();
	TestDestructorResetsOnlyInitializedInstance();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestUartAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestUartAdapterG4: all checks passed\n");
	return 0;
}
