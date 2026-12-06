#include <VHAL.h>
#include <Stm32F1CanSim.h>
#include <Adapter/Port/STM32/F1/CANAdapterF1.h>
#include <cstdio>
#include <vector>


// Host tests for the F1 bxCAN adapter: the FIFO 0 message pending interrupt enable (FMPIE0) against the onReceive handler,
// the bit timing from the APB1 clock of the F1 (at most 36 MHz), the filter banks of CAN1, the refusals, and the mailbox
// placement. The register model is in shim/Stm32F1CanSim.h. The interrupt is pending while FMP0 is not zero and FMPIE0 is
// set (RM0008 section 24.8, and CAN_IER in section 24.9).


namespace {


int failureCount = 0;
std::vector<uint32> receivedIds;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCanAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCanAdapterF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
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


// A started controller at 500 kbit/s on the 36 MHz APB1 clock of the F1, with the FIFO 0 interrupt on as Start() leaves it.
void StartController(CANAdapterF1 &adapter) {
	CANAdapterF1::Parameters params;
	params.nominalBitrate = 500000;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.Start() == ResultStatus::ok);
}


// Installs a handler that records the identifier of each frame it is given.
void RecordFrames(CANAdapterF1 &adapter) {
	adapter.SetOnReceive([](const CANAdapterF1::Frame &frame) {
		receivedIds.push_back(frame.id);
	});
}


// A handler set while a frame waits in FIFO 0 enables FMPIE0, so the pending frame raises the interrupt at once.
void TestHandlerSetOverPendingFrameEnablesFifoInterrupt() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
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
	CANAdapterF1 adapter(CAN1, 36000000U);
	StartController(adapter);
	RecordFrames(adapter);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) != 0);

	adapter.SetOnReceive(nullptr);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) == 0);
}



// A handler set before Start() is not written to IER: Start() enables the interrupt as it always does.
void TestHandlerSetBeforeStartLeavesStartToEnableInterrupt() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
	RecordFrames(adapter);
	EXPECT(simCan1.IER == 0);

	StartController(adapter);
	EXPECT((simCan1.IER & CAN_IER_FMPIE0) != 0);
}



// 500 kbit/s on the 36 MHz APB1 clock: prescaler 9, 8 quanta, TS1 of 6 quanta, so the sample point is at 7/8 = 87.5 %. The
// register holds each count less one, so BRP is 8, TS1 is 5, TS2 is 0 and SJW is 0.
void TestTimingFor500kbitOn36MhzApb1() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
	CANAdapterF1::Parameters params;
	params.nominalBitrate = 500000;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);

	EXPECT_EQ(simCan1.BTR & 0x3FFU, 8);
	EXPECT_EQ((simCan1.BTR >> CAN_BTR_TS1_Pos) & 0xFU, 5);
	EXPECT_EQ((simCan1.BTR >> CAN_BTR_TS2_Pos) & 0x7U, 0);
	EXPECT_EQ((simCan1.BTR >> CAN_BTR_SJW_Pos) & 0x3U, 0);
}



// A data bitrate asks for CAN FD, which bxCAN does not have, so SetParameters() refuses it and the controller stays stopped.
void TestDataBitrateIsRefused() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
	CANAdapterF1::Parameters params;
	params.nominalBitrate = 500000;
	params.dataBitrate = 2000000;
	EXPECT(adapter.SetParameters(params) == ResultStatus::notSupported);
	EXPECT(adapter.Start() != ResultStatus::ok);
}



// CAN1 owns the filter banks 0 to 13. Bank 14 belongs to CAN2, which the F103 does not have, so it is outOfRange.
void TestCan1OwnsFourteenFilterBanks() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
	EXPECT_EQ(adapter.GetFilterCount(false), 14);

	CANAdapterF1::Filter filter;
	filter.id = 0x100;
	filter.mask = 0x7FF;
	EXPECT(adapter.SetFilter(14, filter) == ResultStatus::outOfRange);
	EXPECT(adapter.SetFilter(13, filter) == ResultStatus::ok);
	EXPECT_EQ(simCan1.FA1R & (1U << 13), 1U << 13);
	EXPECT_EQ(simCan1.FS1R & (1U << 13), 1U << 13);
}



// Filters are refused while the controller is on the bus, so a bank is never rewritten under a frame.
void TestFilterWhileStartedIsBusy() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
	StartController(adapter);

	CANAdapterF1::Filter filter;
	filter.id = 0x100;
	filter.mask = 0x7FF;
	EXPECT(adapter.SetFilter(0, filter) == ResultStatus::busy);
	EXPECT(adapter.ClearFilter(0) == ResultStatus::busy);
}



// A frame placed in a free mailbox writes its data, its length and its identifier, and sets TXRQ to start the transmission.
void TestSendPlacesFrameInFreeMailbox() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
	StartController(adapter);

	CANAdapterF1::Frame frame;
	frame.id = 0x123;
	frame.length = 2;
	frame.data[0] = 0x11;
	frame.data[1] = 0x22;
	EXPECT(adapter.Send(frame) == ResultStatus::ok);

	EXPECT_EQ(simCan1.sTxMailBox[0].TDTR & CAN_TDT0R_DLC, 2);
	EXPECT_EQ(simCan1.sTxMailBox[0].TDLR & 0xFFFFU, 0x2211);
	EXPECT_EQ(simCan1.sTxMailBox[0].TIR, (0x123U << CAN_TI0R_STID_Pos) | CAN_TI0R_TXRQ);
}



// Send() before Start() is refused with notReady, and an fd frame is refused with invalidParameter.
void TestSendRefusals() {
	ResetCase();
	CANAdapterF1 adapter(CAN1, 36000000U);
	CANAdapterF1::Frame frame;
	frame.id = 0x10;
	EXPECT(adapter.Send(frame) == ResultStatus::notReady);

	StartController(adapter);
	frame.fd = true;
	EXPECT(adapter.Send(frame) == ResultStatus::invalidParameter);
}



// The USB and the bxCAN share the 512-byte SRAM (RM0008 section 23.2). With the USB clock on the USB owns it, so SetParameters() refuses
// with busy before it writes a register, and the same call succeeds once the USB clock is off. The USB side of the same rule is in
// TestUsbF1Port.cpp (TestClockAndSharedMemoryRefusals).
void TestSharedSramRefusesWhileUsbClockOn() {
	ResetCase();
	simRcc.APB1ENR = static_cast<uint32>(simRcc.APB1ENR | RCC_APB1ENR_USBEN);
	CANAdapterF1 adapter(CAN1, 36000000U);
	CANAdapterF1::Parameters params;
	params.nominalBitrate = 500000;
	uint32 mcrBefore = simCan1.MCR;
	EXPECT(adapter.SetParameters(params) == ResultStatus::busy);
	EXPECT(simCan1.MCR == mcrBefore);

	simRcc.APB1ENR = static_cast<uint32>(simRcc.APB1ENR & ~RCC_APB1ENR_USBEN);
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
}

} // namespace


int main() {
	TestHandlerSetOverPendingFrameEnablesFifoInterrupt();
	TestClearingHandlerDisablesFifoInterrupt();
	TestHandlerSetBeforeStartLeavesStartToEnableInterrupt();
	TestTimingFor500kbitOn36MhzApb1();
	TestDataBitrateIsRefused();
	TestCan1OwnsFourteenFilterBanks();
	TestFilterWhileStartedIsBusy();
	TestSendPlacesFrameInFreeMailbox();
	TestSendRefusals();
	TestSharedSramRefusesWhileUsbClockOn();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all CAN checks passed\n");
	return 0;
}
