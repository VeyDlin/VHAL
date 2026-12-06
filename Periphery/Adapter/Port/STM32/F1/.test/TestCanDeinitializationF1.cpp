#include <VHAL.h>
#include <Stm32F1CanSim.h>
#include <Adapter/Port/STM32/F1/CANAdapterF1.h>
#include <cstdio>


// Host tests of the F1 bxCAN Deinitialization(). The controller leaves the bus: pending transmit requests are aborted, it enters
// sleep mode, and its interrupts are cleared. The filter banks, the bit timing and the clock are not written. The register model
// is in shim/Stm32F1CanSim.h.


namespace {


using Can = CANAdapterF1;


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCanDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCanDeinitializationF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	simCan1.Reset();
	simRcc.APB1ENR = RCC_APB1ENR_CAN1EN;
	simPrimask = 0;
	simSleepAcknowledgeStuck = false;
}


Can::Filter MakeFilter() {
	Can::Filter filter;
	filter.id = 0x100;
	filter.mask = 0x7FF;
	return filter;
}


// A started controller at 500 kbit/s on the 36 MHz APB1 clock, with one filter bank set.
void StartWithFilter(Can& adapter) {
	Can::Parameters parameters;
	parameters.nominalBitrate = 500000;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(adapter.SetFilter(13, MakeFilter()) == ResultStatus::ok);
	EXPECT(adapter.Start() == ResultStatus::ok);
}


// The call aborts the pending requests, sets SLEEP and clears INRQ, and clears IER. The filter banks, the bit timing and the
// APB1 clock stay as they were.
void TestDeinitializationSleepsControllerAndKeepsFiltersAndTiming() {
	ResetCase();
	Can adapter(CAN1, 36000000U);
	StartWithFilter(adapter);

	uint32 fa1rBefore = simCan1.FA1R;
	uint32 fs1rBefore = simCan1.FS1R;
	uint32 fm1rBefore = simCan1.FM1R;
	uint32 ffa1rBefore = simCan1.FFA1R;
	uint32 fmrBefore = simCan1.FMR;
	uint32 filterFr1Before = simCan1.sFilterRegister[13].FR1;
	uint32 filterFr2Before = simCan1.sFilterRegister[13].FR2;
	uint32 btrBefore = simCan1.BTR;
	uint32 clockBefore = simRcc.APB1ENR;

	EXPECT(simCan1.IER != 0);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	EXPECT((simCan1.MCR & CAN_MCR_SLEEP) != 0);
	EXPECT((simCan1.MCR & CAN_MCR_INRQ) == 0);
	EXPECT((simCan1.MSR & CAN_MSR_SLAK) != 0);
	EXPECT((simCan1.MSR & CAN_MSR_INAK) == 0);
	EXPECT_EQ(simCan1.IER, 0);
	EXPECT((simCan1.TSR & (CAN_TSR_ABRQ0 | CAN_TSR_ABRQ1 | CAN_TSR_ABRQ2)) == (CAN_TSR_ABRQ0 | CAN_TSR_ABRQ1 | CAN_TSR_ABRQ2));

	EXPECT_EQ(simCan1.FA1R, fa1rBefore);
	EXPECT_EQ(simCan1.FS1R, fs1rBefore);
	EXPECT_EQ(simCan1.FM1R, fm1rBefore);
	EXPECT_EQ(simCan1.FFA1R, ffa1rBefore);
	EXPECT_EQ(simCan1.FMR, fmrBefore);
	EXPECT_EQ(simCan1.sFilterRegister[13].FR1, filterFr1Before);
	EXPECT_EQ(simCan1.sFilterRegister[13].FR2, filterFr2Before);
	EXPECT_EQ(simCan1.BTR, btrBefore);
	EXPECT_EQ(simRcc.APB1ENR, clockBefore);
}


// The before-hook runs first, and a failing one stops the call with the controller still running. The after-hook sees the
// controller asleep and its interrupts off.
void TestHooksRunInOrderAndFailingBeforeChangesNothing() {
	ResetCase();
	Can adapter(CAN1, 36000000U);
	StartWithFilter(adapter);

	int beforeCount = 0;
	int afterCount = 0;
	bool asleepInAfter = false;
	ResultStatus beforeResult = ResultStatus::error;

	adapter.beforePeripheryDeinitialization = [&beforeCount, &beforeResult]() -> ResultStatus {
		beforeCount++;
		return beforeResult;
	};
	adapter.afterPeripheryDeinitialization = [&afterCount, &asleepInAfter]() -> ResultStatus {
		afterCount++;
		asleepInAfter = (simCan1.MSR & CAN_MSR_SLAK) != 0 && simCan1.IER == 0;
		return ResultStatus::ok;
	};

	uint32 mcrBefore = simCan1.MCR;
	uint32 ierBefore = simCan1.IER;
	EXPECT(adapter.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(beforeCount, 1);
	EXPECT_EQ(afterCount, 0);
	EXPECT_EQ(simCan1.MCR, mcrBefore);
	EXPECT_EQ(simCan1.IER, ierBefore);

	beforeResult = ResultStatus::ok;
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(beforeCount, 2);
	EXPECT_EQ(afterCount, 1);
	EXPECT(asleepInAfter);
}


// A sleep request that is never acknowledged times out. The call returns timeout and the after-hook does not run. A second
// call, once the controller acknowledges, completes the deinitialization.
void TestSleepAcknowledgeTimeoutLeavesAfterHookAndRetryWorks() {
	ResetCase();
	int afterCount = 0;
	{
		Can adapter(CAN1, 36000000U);
		StartWithFilter(adapter);
		adapter.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};

		simSleepAcknowledgeStuck = true;
		EXPECT(adapter.Deinitialization() == ResultStatus::timeout);
		EXPECT_EQ(afterCount, 0);
		EXPECT(simCan1.IER != 0);

		simSleepAcknowledgeStuck = false;
		EXPECT(adapter.Deinitialization() == ResultStatus::ok);
		EXPECT_EQ(afterCount, 1);
		EXPECT_EQ(simCan1.IER, 0);
	}
	EXPECT_EQ(afterCount, 1);
}


// With the APB1 clock off the registers cannot be written, so the call returns notReady and leaves the interrupts on.
void TestClockOffChangesNothing() {
	ResetCase();
	Can adapter(CAN1, 36000000U);
	StartWithFilter(adapter);
	uint32 ierBefore = simCan1.IER;

	simRcc.APB1ENR = 0;
	EXPECT(adapter.Deinitialization() == ResultStatus::notReady);
	EXPECT_EQ(simCan1.IER, ierBefore);

	simRcc.APB1ENR = RCC_APB1ENR_CAN1EN;
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
}


// After the call, the operations that return a status return noInit and write nothing.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetCase();
	Can adapter(CAN1, 36000000U);
	StartWithFilter(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	uint32 mcrBefore = simCan1.MCR;
	uint32 ierBefore = simCan1.IER;
	uint32 fa1rBefore = simCan1.FA1R;
	uint32 tirBefore = simCan1.sTxMailBox[0].TIR;
	Can::Frame frame;

	EXPECT(adapter.Start() == ResultStatus::noInit);
	EXPECT(adapter.Stop() == ResultStatus::noInit);
	EXPECT(adapter.SetFilter(1, MakeFilter()) == ResultStatus::noInit);
	EXPECT(adapter.ClearFilter(13) == ResultStatus::noInit);
	EXPECT(adapter.Send(frame) == ResultStatus::noInit);
	EXPECT(adapter.Receive().Error() == ResultStatus::noInit);
	EXPECT(adapter.RecoverFromBusOff() == ResultStatus::noInit);

	EXPECT_EQ(simCan1.MCR, mcrBefore);
	EXPECT_EQ(simCan1.IER, ierBefore);
	EXPECT_EQ(simCan1.FA1R, fa1rBefore);
	EXPECT_EQ(simCan1.sTxMailBox[0].TIR, tirBefore);
}


// SetParameters() brings the controller back: it is configured again, and it starts and sends.
void TestSetParametersRestoresOperations() {
	ResetCase();
	Can adapter(CAN1, 36000000U);
	StartWithFilter(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	Can::Parameters parameters;
	parameters.nominalBitrate = 500000;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(adapter.Start() == ResultStatus::ok);

	Can::Frame frame;
	frame.id = 0x123;
	EXPECT(adapter.Send(frame) == ResultStatus::ok);
}


// The destructor of a started adapter leaves the controller asleep. A never-initialized adapter does nothing: it neither runs
// the after-hook nor touches the interrupt enables.
void TestDestructorDeinitializesOnlyInitializedAdapter() {
	ResetCase();
	int afterCount = 0;
	{
		Can adapter(CAN1, 36000000U);
		StartWithFilter(adapter);
		adapter.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};
	}
	EXPECT((simCan1.MCR & CAN_MCR_SLEEP) != 0);
	EXPECT_EQ(simCan1.IER, 0);
	EXPECT_EQ(afterCount, 1);

	simCan1.IER = CAN_IER_FMPIE0;
	{
		Can neverInitialized(CAN1, 36000000U);
		neverInitialized.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};
	}
	EXPECT_EQ(simCan1.IER, CAN_IER_FMPIE0);
	EXPECT_EQ(afterCount, 1);
}


}


int main() {
	TestDeinitializationSleepsControllerAndKeepsFiltersAndTiming();
	TestHooksRunInOrderAndFailingBeforeChangesNothing();
	TestSleepAcknowledgeTimeoutLeavesAfterHookAndRetryWorks();
	TestClockOffChangesNothing();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorDeinitializesOnlyInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestCanDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestCanDeinitializationF1: all checks passed\n");
	return 0;
}
