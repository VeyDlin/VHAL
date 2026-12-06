#include <VHAL.h>
#include <Stm32F4CanSim.h>
#include <Adapter/Port/STM32/F4/CANAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 bxCAN Deinitialization(). It aborts the mailboxes, requests initialization and then sleep mode, and
// disables the interrupts of its own controller. The filter banks of CAN1 stay, and so does the other controller. The register
// model is in shim/Stm32F4CanSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCanDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


constexpr uint32 Can1ClockBits = RCC_APB1ENR_CAN1EN;
constexpr uint32 BothClockBits = RCC_APB1ENR_CAN1EN | RCC_APB1ENR_CAN2EN;
constexpr uint32 AbortBits = CAN_TSR_ABRQ0 | CAN_TSR_ABRQ1 | CAN_TSR_ABRQ2;


// Both controllers are clocked and reset, and the shim's interrupt and filter registers hold no value.
void ResetCase() {
	simCan1.Reset();
	simCan2.Reset();
	simRcc.APB1ENR = BothClockBits;
	simPrimask = 0;
}


// Gives the controller its timing. Initialization() leaves it in initialization mode, as a configured controller is.
void Configure(CANAdapterF4& can) {
	CANAdapterF4::Parameters parameters;
	parameters.nominalBitrate = 500000;
	EXPECT(can.SetParameters(parameters) == ResultStatus::ok);
}


// Every operation that returns a status, as the caller reaches it.
void ExpectAllOperationsRefused(CANAdapterF4& can) {
	CANAdapterF4::Filter filter;
	CANAdapterF4::Frame frame;

	EXPECT(can.Start() == ResultStatus::noInit);
	EXPECT(can.Stop() == ResultStatus::noInit);
	EXPECT(can.SetFilter(0, filter) == ResultStatus::noInit);
	EXPECT(can.ClearFilter(0) == ResultStatus::noInit);
	EXPECT(can.Send(frame) == ResultStatus::noInit);
	EXPECT(can.Receive().IsErr());
	EXPECT(can.Receive().Error() == ResultStatus::noInit);
	EXPECT(can.RecoverFromBusOff() == ResultStatus::noInit);
}


// The call requests initialization mode, then sleep mode, and turns the controller's interrupts off.
void TestDeinitializationSleepsControllerAndDisablesInterrupts() {
	ResetCase();
	CANAdapterF4 can(CAN1, 42000000U);
	Configure(can);
	simCan1.IER = CAN_IER_FMPIE0 | CAN_IER_TMEIE | CAN_IER_ERRIE;

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	EXPECT((simCan1.MCR & CAN_MCR_SLEEP) != 0);
	EXPECT((simCan1.MCR & CAN_MCR_INRQ) == 0);
	EXPECT((simCan1.MSR & CAN_MSR_SLAK) != 0);
	EXPECT(simCan1.IER == 0);
	EXPECT((simCan1.TSR & AbortBits) == AbortBits);
}


// The filter banks of CAN1 are not touched by the call on CAN1 or on CAN2, which uses the same banks.
void TestFilterBanksAreLeftAlone() {
	ResetCase();
	CANAdapterF4 can1(CAN1, 42000000U);
	CANAdapterF4 can2(CAN2, 42000000U);
	Configure(can1);
	Configure(can2);
	simCan1.FA1R = 0x00000003U;
	simCan1.FS1R = 0x00000001U;
	simCan1.FM1R = 0x00000002U;
	simCan1.sFilterRegister[0].FR1 = 0x00000123U;
	simCan1.sFilterRegister[1].FR2 = 0x00000456U;

	EXPECT(can1.Deinitialization() == ResultStatus::ok);
	EXPECT(can2.Deinitialization() == ResultStatus::ok);
	EXPECT(simCan1.FA1R == 0x00000003U);
	EXPECT(simCan1.FS1R == 0x00000001U);
	EXPECT(simCan1.FM1R == 0x00000002U);
	EXPECT(simCan1.sFilterRegister[0].FR1 == 0x00000123U);
	EXPECT(simCan1.sFilterRegister[1].FR2 == 0x00000456U);
}


// The call on CAN2 leaves CAN1 running: its controller, and its interrupt enables, keep their values.
void TestOtherControllerIsUntouched() {
	ResetCase();
	CANAdapterF4 can1(CAN1, 42000000U);
	CANAdapterF4 can2(CAN2, 42000000U);
	Configure(can1);
	Configure(can2);
	simCan1.IER = CAN_IER_FMPIE0;
	uint32 can1Mcr = simCan1.MCR;

	EXPECT(can2.Deinitialization() == ResultStatus::ok);
	EXPECT((simCan2.MCR & CAN_MCR_SLEEP) != 0);
	EXPECT(simCan2.IER == 0);
	EXPECT(simCan1.MCR == can1Mcr);
	EXPECT(simCan1.IER == CAN_IER_FMPIE0);
}


// After Deinitialization() every operation that returns a status is refused.
void TestOperationsRefusedAfterDeinitialization() {
	ResetCase();
	CANAdapterF4 can(CAN1, 42000000U);
	Configure(can);

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(can);
}


// SetParameters() after the deinitialization brings the controller back, and it starts again.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetCase();
	CANAdapterF4 can(CAN1, 42000000U);
	Configure(can);

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	Configure(can);
	EXPECT(can.Start() == ResultStatus::ok);
	EXPECT((simCan1.MCR & CAN_MCR_INRQ) == 0);
	EXPECT((simCan1.MSR & CAN_MSR_INAK) == 0);
}


// The hooks run in order, and the after-hook sees the sleep acknowledged.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	CANAdapterF4 can(CAN1, 42000000U);
	std::vector<int> order;
	bool sleepAtAfter = false;

	Configure(can);
	can.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	can.afterPeripheryDeinitialization = [&order, &sleepAtAfter]() -> ResultStatus {
		order.push_back(3);
		sleepAtAfter = (simCan1.MSR & CAN_MSR_SLAK) != 0;
		return ResultStatus::ok;
	};

	EXPECT(can.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(sleepAtAfter);
}


// A failing before-hook changes nothing: no sleep is requested, the interrupts stay, and the after-hook does not run.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	CANAdapterF4 can(CAN1, 42000000U);
	int afterCalls = 0;

	Configure(can);
	simCan1.IER = CAN_IER_FMPIE0;
	can.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::error; };
	can.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(can.Deinitialization() == ResultStatus::error);
	EXPECT((simCan1.MCR & CAN_MCR_SLEEP) == 0);
	EXPECT(simCan1.IER == CAN_IER_FMPIE0);
	EXPECT(afterCalls == 0);
	EXPECT(can.Stop() != ResultStatus::noInit);
}


// A clock that is off makes the call return notReady, and the state stays initialized.
void TestClockOffReturnsNotReadyAndKeepsState() {
	ResetCase();
	CANAdapterF4 can(CAN1, 42000000U);
	Configure(can);
	simRcc.APB1ENR = 0;

	EXPECT(can.Deinitialization() == ResultStatus::notReady);
	simRcc.APB1ENR = Can1ClockBits;
	EXPECT(can.Stop() != ResultStatus::noInit);
}


// A never-initialized controller has nothing to turn off, so its destructor leaves the interrupts alone.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	simCan1.IER = CAN_IER_FMPIE0;
	{
		CANAdapterF4 can(CAN1, 42000000U);
	}
	EXPECT(simCan1.IER == CAN_IER_FMPIE0);
	EXPECT((simCan1.MCR & CAN_MCR_SLEEP) == 0);
}


// An initialized controller is put to sleep when its adapter goes out of scope.
void TestInitializedDestructorSleepsController() {
	ResetCase();
	{
		CANAdapterF4 can(CAN1, 42000000U);
		Configure(can);
	}
	EXPECT((simCan1.MCR & CAN_MCR_SLEEP) != 0);
	EXPECT(simCan1.IER == 0);
}


}


int main() {
	TestDeinitializationSleepsControllerAndDisablesInterrupts();
	TestFilterBanksAreLeftAlone();
	TestOtherControllerIsUntouched();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestClockOffReturnsNotReadyAndKeepsState();
	TestNeverInitializedDestructorDoesNothing();
	TestInitializedDestructorSleepsController();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestCanDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestCanDeinitializationF4: all checks passed\n");
	return 0;
}
