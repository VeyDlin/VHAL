#include <VHAL.h>
#include <Stm32F4CanSim.h>
#include <Adapter/Port/STM32/F4/CANAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests for the F4 bxCAN adapter: the FIFO 0 message pending interrupt enable (FMPIE0) against the onReceive handler.
// The register model is in shim/Stm32F4CanSim.h. The interrupt is pending while FMP0 is not zero and FMPIE0 is set (RM0090
// section 32.8, and FMPIE0 in section 32.9.2).


namespace {


int failureCount = 0;
std::vector<uint32> receivedIds;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCanAdapterF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCanAdapterF4.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


// The FMPIE0 interrupt is pending when a frame waits in FIFO 0 and the enable is set.
bool FifoInterruptPending() {
	return (simCan1.RF0R & CAN_RF0R_FMP0) != 0 && (simCan1.IER & CAN_IER_FMPIE0) != 0;
}


void ResetCase() {
	simCan1.Reset();
	simRcc.APB1ENR = RCC_APB1ENR_CAN1EN;
	simPrimask = 0;
	receivedIds.clear();
}


// A started controller at 500 kbit/s on a 42 MHz kernel clock, with the FIFO 0 interrupt on as Start() leaves it.
void StartController(CANAdapterF4 &adapter) {
	CANAdapterF4::Parameters params;
	params.nominalBitrate = 500000;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.Start() == ResultStatus::ok);
}


// Installs a handler that records the identifier of each frame it is given.
void RecordFrames(CANAdapterF4 &adapter) {
	adapter.SetOnReceive([](const CANAdapterF4::Frame &frame) {
		receivedIds.push_back(frame.id);
	});
}


// A handler set while a frame waits in FIFO 0 enables FMPIE0, so the pending frame raises the interrupt at once.
void TestHandlerSetOverPendingFrameEnablesFifoInterrupt() {
	ResetCase();
	CANAdapterF4 adapter(CAN1, 42000000U);
	StartController(adapter);

	// The first frame arrives with no handler. The interrupt leaves it for Receive() and switches FMPIE0 off.
	CanSimQueueFrame(0x123, 2, 0x11, 0x22);
	adapter.IrqHandler();
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) == 0);
	EXPECT(static_cast<bool>(adapter.Receive()));

	// A second frame waits in FIFO 0 with the enable off. Setting the handler must enable it.
	CanSimQueueFrame(0x456, 1, 0x33, 0);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) == 0);
	RecordFrames(adapter);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) != 0);
	EXPECT(FifoInterruptPending());

	adapter.IrqHandler();
	EXPECT_EQ(receivedIds.size(), 1);
	EXPECT_EQ(receivedIds.empty() ? 0 : receivedIds[0], 0x456);
	EXPECT((simCan1.RF0R & CAN_RF0R_FMP0) == 0);
}


// Clearing the handler switches FMPIE0 off, so the frames left for Receive() do not re-enter the interrupt.
void TestClearingHandlerDisablesFifoInterrupt() {
	ResetCase();
	CANAdapterF4 adapter(CAN1, 42000000U);
	StartController(adapter);
	RecordFrames(adapter);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) != 0);

	adapter.SetOnReceive(nullptr);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) == 0);
}


// A handler set before Start() is not written to IER: Start() enables the interrupt as it always does.
void TestHandlerSetBeforeStartLeavesStartToEnableInterrupt() {
	ResetCase();
	CANAdapterF4 adapter(CAN1, 42000000U);
	RecordFrames(adapter);
	EXPECT(simCan1.IER == 0);

	StartController(adapter);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) != 0);
}


} // namespace


int main() {
	TestHandlerSetOverPendingFrameEnablesFifoInterrupt();
	TestClearingHandlerDisablesFifoInterrupt();
	TestHandlerSetBeforeStartLeavesStartToEnableInterrupt();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all CAN checks passed\n");
	return 0;
}
