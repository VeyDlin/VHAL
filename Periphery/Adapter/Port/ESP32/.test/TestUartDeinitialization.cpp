#include <VHAL.h>
#include <driver/uart.h>
#include <Adapter/Port/ESP32/Common/UartAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 UART adapter, against the driver stand-in in shim/driver/uart.h. The adapter ends
// its receive task, then deletes the driver that Initialization() installed on its own port. The other port is untouched. A
// failed driver delete returns error and keeps the state, so a second call finishes the job.

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestUARTDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define UART_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	uartStubRegistry = {};
	freertosCallLog.clear();
	freertosLiveTasks.clear();
	freertosTaskCount = 0;
	hookLog.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (freertosCallLog.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != freertosCallLog[i]) {
			return false;
		}
	}

	return true;
}


// Exposes the state the adapter keeps for its own checks.
class UartProbe : public UartAdapterESP {
public:
	UartProbe(uart_port_t uartPort, int tx, int rx) : UartAdapterESP(uartPort, tx, rx) { }

	bool ContinuousRx() const {
		return continuousAsyncRxMode;
	}


	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// Starts the receive task that a continuous receive keeps running.
void SetUpWithReceiveTask(UartProbe& uart) {
	uart.SetParameters(UartProbe::Parameters());
	UART_TRUE(uart.SetContinuousAsyncRxMode(true) == ResultStatus::ok);
}


// The receive task ends before the driver of the same port is deleted, and the cached receive mode is cleared.
void TestDeinitializationEndsTheRxTaskThenDeletesItsDriver() {
	ResetDriver();
	UartProbe uart(UART_NUM_1, 4, 5);
	SetUpWithReceiveTask(uart);
	UART_TRUE(freertosLiveTasks.size() == 1);
	freertosCallLog.clear();

	UART_TRUE(uart.Deinitialization() == ResultStatus::ok);
	UART_TRUE(CallsAre({ "vTaskDelete", "uart_driver_delete:1" }));
	UART_TRUE(freertosLiveTasks.empty());
	UART_TRUE(!UartStubInstalled(UART_NUM_1));
	UART_TRUE(!uart.ContinuousRx());
	UART_TRUE(uart.State() == IAdapter::PeripheryState::deinitialized);
}


// A second adapter on the other port keeps its driver and is not in the call log.
void TestNeighbourPortIsUntouched() {
	ResetDriver();
	UartProbe uart1(UART_NUM_1, 4, 5);
	UartProbe uart2(UART_NUM_2, 6, 7);
	uart1.SetParameters(UartProbe::Parameters());
	uart2.SetParameters(UartProbe::Parameters());
	freertosCallLog.clear();

	UART_TRUE(uart1.Deinitialization() == ResultStatus::ok);
	UART_TRUE(CallsAre({ "uart_driver_delete:1" }));
	UART_TRUE(UartStubInstalled(UART_NUM_2));
	UART_TRUE(uart2.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the driver still installed. The after-hook sees it released and the state deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	UartProbe uart(UART_NUM_1, 4, 5);
	uart.SetParameters(UartProbe::Parameters());

	uart.beforePeripheryDeinitialization = [&uart]() -> ResultStatus {
		hookLog.push_back(UartStubInstalled(UART_NUM_1) ? "before:installed" : "before:released");
		UART_TRUE(uart.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	uart.afterPeripheryDeinitialization = [&uart]() -> ResultStatus {
		hookLog.push_back(!UartStubInstalled(UART_NUM_1) ? "after:released" : "after:installed");
		UART_TRUE(uart.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	UART_TRUE(uart.Deinitialization() == ResultStatus::ok);
	UART_TRUE(hookLog.size() == 2);
	UART_TRUE(hookLog.size() == 2 && hookLog[0] == "before:installed");
	UART_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the driver and the state unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	UartProbe uart(UART_NUM_1, 4, 5);
	uart.SetParameters(UartProbe::Parameters());
	uart.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	freertosCallLog.clear();

	UART_TRUE(uart.Deinitialization() == ResultStatus::error);
	UART_TRUE(freertosCallLog.empty());
	UART_TRUE(UartStubInstalled(UART_NUM_1));
	UART_TRUE(uart.State() == IAdapter::PeripheryState::initialized);
}


// A failed driver delete returns error, keeps the driver and the state, and runs no after-hook. A second call finishes the job.
void TestFailedDriverDeleteKeepsStateAndRetries() {
	ResetDriver();
	UartProbe uart(UART_NUM_1, 4, 5);
	uart.SetParameters(UartProbe::Parameters());
	bool afterRan = false;
	uart.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	uartStubRegistry.failCall = "uart_driver_delete";

	UART_TRUE(uart.Deinitialization() == ResultStatus::error);
	UART_TRUE(UartStubInstalled(UART_NUM_1));
	UART_TRUE(uart.State() == IAdapter::PeripheryState::initialized);
	UART_TRUE(!afterRan);

	UART_TRUE(uart.Deinitialization() == ResultStatus::ok);
	UART_TRUE(!UartStubInstalled(UART_NUM_1));
	UART_TRUE(uart.State() == IAdapter::PeripheryState::deinitialized);
	UART_TRUE(afterRan);
}


// Transfers return noInit until the next SetParameters(), which brings the driver back and the transfers work again.
void TestTransfersRefuseThenWorkAgain() {
	ResetDriver();
	UartProbe uart(UART_NUM_1, 4, 5);
	uart.SetParameters(UartProbe::Parameters());
	uint8 data[1] = { 0x5A };
	UART_TRUE(uart.Deinitialization() == ResultStatus::ok);

	UART_TRUE(uart.WriteArray(data, 1) == ResultStatus::noInit);
	UART_TRUE(uart.ReadArray(data, 1) == ResultStatus::noInit);

	UART_TRUE(uart.SetParameters(UartProbe::Parameters()) == ResultStatus::ok);
	UART_TRUE(uart.State() == IAdapter::PeripheryState::initialized);
	UART_TRUE(uart.WriteArray(data, 1) == ResultStatus::ok);
}


// A never-initialized adapter's destructor deletes nothing. An initialized one deletes its driver.
void TestDestructorReleasesOnlyAnInitializedAdapter() {
	ResetDriver();
	{
		UartProbe neverInitialized(UART_NUM_1, 4, 5);
		freertosCallLog.clear();
	}
	UART_TRUE(freertosCallLog.empty());

	ResetDriver();
	{
		UartProbe initialized(UART_NUM_1, 4, 5);
		initialized.SetParameters(UartProbe::Parameters());
		freertosCallLog.clear();
	}
	UART_TRUE(CallsAre({ "uart_driver_delete:1" }));
	UART_TRUE(!UartStubInstalled(UART_NUM_1));
}


}


int main() {
	TestDeinitializationEndsTheRxTaskThenDeletesItsDriver();
	TestNeighbourPortIsUntouched();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestFailedDriverDeleteKeepsStateAndRetries();
	TestTransfersRefuseThenWorkAgain();
	TestDestructorReleasesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestUARTDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestUARTDeinitialization: all checks passed\n");
	return 0;
}
