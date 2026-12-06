#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/UARTAdapter001.h>

#include <vector>


namespace {


void ResetRegisters() {
	simUart0 = {};
	simUart1 = {};
	simSyscon = {};
}


// Exposes the transfer states the adapter keeps.
class UARTProbe : public UARTAdapter001 {
public:
	using UARTAdapter001::UARTAdapter001;

	ResultStatus RxState() const {
		return rxState;
	}

	ResultStatus TxState() const {
		return txState;
	}

	bool ContinuousAsyncRxMode() const {
		return continuousAsyncRxMode;
	}
};


// A running receive and a running transmit set the interrupt enables. Deinitialization ends both, clears every enable, and
// returns both states to ready. The other instance and the clock gate are left as they were.
void TestDeinitializationEndsTransfersAndDisablesInterrupts() {
	ResetRegisters();
	UARTProbe uart(CMSDK_UART0, 48000000);
	VHAL_CHECK(uart.SetParameters({}) == ResultStatus::ok);
	uint8 receiveBuffer[4] = {};
	uint8 transmitBuffer[2] = {0x11, 0x22};
	VHAL_CHECK(uart.ReadArrayAsync(receiveBuffer, 4) == ResultStatus::ok);
	VHAL_CHECK(uart.WriteArrayAsync(transmitBuffer, 2) == ResultStatus::ok);
	VHAL_CHECK_EQ(simUart0.IER & 0x7, 0x7);
	simUart1.IER = (1 << 1);
	uint32 clockGate = simSyscon.APB_CLKEN;

	VHAL_CHECK(uart.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simUart0.IER, 0);
	VHAL_CHECK(uart.RxState() == ResultStatus::ready);
	VHAL_CHECK(uart.TxState() == ResultStatus::ready);
	VHAL_CHECK_EQ(simUart1.IER, 1 << 1);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN, clockGate);
}


// Deinitialization clears the continuous receive mode, which a fresh adapter does not have, and the receive interrupts it enabled.
void TestDeinitializationClearsContinuousReceiveMode() {
	ResetRegisters();
	UARTProbe uart(CMSDK_UART0, 48000000);
	VHAL_CHECK(uart.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(uart.SetContinuousAsyncRxMode(true) == ResultStatus::ok);
	VHAL_CHECK(uart.ContinuousAsyncRxMode());

	VHAL_CHECK(uart.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(!uart.ContinuousAsyncRxMode());
	VHAL_CHECK_EQ(simUart0.IER & 0x7, 0);
}


// Every status operation refuses with noInit once deinitialized. A following SetParameters() works again, and the transmit
// and receive operations run.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	UARTProbe uart(CMSDK_UART0, 48000000);
	// The line is idle: the transmitter and the THR are empty, so a blocking write completes. The status is set before the first
	// call, because the blocking path polls it, and the sim tick that ends a poll is not advanced by the shim.
	simUart0.LSR = (1 << 5) | (1 << 6);
	VHAL_CHECK(uart.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(uart.Deinitialization() == ResultStatus::ok);

	uint8 buffer[2] = {0x33, 0x44};
	VHAL_CHECK(uart.WriteArray(buffer, 2) == ResultStatus::noInit);
	VHAL_CHECK(uart.WriteArrayAsync(buffer, 2) == ResultStatus::noInit);
	VHAL_CHECK(uart.ReadArrayAsync(buffer, 2) == ResultStatus::noInit);
	VHAL_CHECK(uart.GetRxState() == ResultStatus::noInit);
	VHAL_CHECK(uart.SetContinuousAsyncRxMode(true) == ResultStatus::noInit);
	VHAL_CHECK_EQ(simUart0.IER, 0);

	VHAL_CHECK(uart.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(uart.WriteArray(buffer, 2) == ResultStatus::ok);
	VHAL_CHECK(uart.GetRxState() == ResultStatus::ready);
}


// A before-hook that fails leaves the port running: nothing is changed, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	UARTProbe uart(CMSDK_UART0, 48000000);
	VHAL_CHECK(uart.SetParameters({}) == ResultStatus::ok);
	uint8 buffer[2] = {0x55, 0x66};
	VHAL_CHECK(uart.WriteArrayAsync(buffer, 2) == ResultStatus::ok);
	uart.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	VHAL_CHECK(uart.Deinitialization() == ResultStatus::error);
	VHAL_CHECK_EQ(simUart0.IER & (1 << 1), 1 << 1);
	VHAL_CHECK(uart.TxState() == ResultStatus::busy);
	VHAL_CHECK(uart.GetTxState() == ResultStatus::busy);
}


// The before-hook runs while the transfer is still enabled, and the after-hook runs once the port has turned off.
void TestHooksRunInOrder() {
	ResetRegisters();
	UARTProbe uart(CMSDK_UART0, 48000000);
	VHAL_CHECK(uart.SetParameters({}) == ResultStatus::ok);
	uint8 buffer[2] = {0x77, 0x88};
	VHAL_CHECK(uart.WriteArrayAsync(buffer, 2) == ResultStatus::ok);
	std::vector<int> order;
	uint32 ierInBeforeHook = 0;
	uint32 ierInAfterHook = 0xFF;
	uart.beforePeripheryDeinitialization = [&order, &ierInBeforeHook]() -> ResultStatus {
		order.push_back(1);
		ierInBeforeHook = simUart0.IER;
		return ResultStatus::ok;
	};
	uart.afterPeripheryDeinitialization = [&order, &ierInAfterHook]() -> ResultStatus {
		order.push_back(3);
		ierInAfterHook = simUart0.IER;
		return ResultStatus::ok;
	};

	VHAL_CHECK(uart.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(ierInBeforeHook & (1 << 1), 1 << 1);
	VHAL_CHECK_EQ(ierInAfterHook, 0);
	VHAL_CHECK(order == std::vector<int>({1, 3}));
}


// The destructor turns an initialized port off.
void TestDestructorStopsInitializedUart() {
	ResetRegisters();
	{
		UARTAdapter001 uart(CMSDK_UART0, 48000000);
		VHAL_CHECK(uart.SetParameters({}) == ResultStatus::ok);
		simUart0.IER = 0x7;
	}

	VHAL_CHECK_EQ(simUart0.IER, 0);
}


// The destructor of a port that was never initialized does not touch the block.
void TestDestructorLeavesNeverInitializedUart() {
	ResetRegisters();
	{
		UARTAdapter001 uart(CMSDK_UART0, 48000000);
		simUart0.IER = 0x5;
	}

	VHAL_CHECK_EQ(simUart0.IER, 0x5);
}


}


int main() {
	TestDeinitializationEndsTransfersAndDisablesInterrupts();
	TestDeinitializationClearsContinuousReceiveMode();
	TestDeinitializedRefusesAndRestores();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorStopsInitializedUart();
	TestDestructorLeavesNeverInitializedUart();

	return VhalCheck::Finish("TestUartAdapter001");
}
