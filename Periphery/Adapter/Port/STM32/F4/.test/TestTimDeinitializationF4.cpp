#include <VHAL.h>
#include <Stm32F4TimSim.h>
#include <Adapter/Port/STM32/F4/TIMAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 TIM Deinitialization(). The register model and the LL_TIM_DeInit record are in shim/Stm32F4TimSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


TIM_TypeDef regs;
TIM_TypeDef otherRegs;


void ResetCase() {
	regs = TIM_TypeDef();
	otherRegs = TIM_TypeDef();
	simTimDeInitCalls.clear();
	simTimDeInitFails = false;
}


// Every operation that returns a status returns noInit: the contract's wrappers, and the port's own SetPrescaler().
void ExpectAllOperationsRefused(TIMAdapterF4& tim) {
	EXPECT(tim.SetPrescaler(10) == ResultStatus::noInit);
	EXPECT(tim.ConfigOutputCompareParameters({}) == ResultStatus::noInit);
	EXPECT(tim.ConfigInputCaptureParameters({}) == ResultStatus::noInit);
	EXPECT(tim.ConfigBreakAndDeadTimeParameters({}) == ResultStatus::noInit);
	EXPECT(tim.EnableInterrupt({}) == ResultStatus::noInit);
	EXPECT(tim.DisableInterrupt({}) == ResultStatus::noInit);
	EXPECT(tim.EnableDMARequest({}) == ResultStatus::noInit);
	EXPECT(tim.DisableDMARequest({}) == ResultStatus::noInit);
}


// The call resets the timer's own instance, and only that one: the register of the other timer keeps its value.
void TestDeinitializationResetsOwnInstanceOnly() {
	ResetCase();
	TIMAdapterF4 tim(&regs, 84000000U);

	EXPECT(tim.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);
	regs.CR1 = 1;
	otherRegs.CR1 = 1;

	EXPECT(tim.Deinitialization() == ResultStatus::ok);
	EXPECT(simTimDeInitCalls.size() == 1);
	EXPECT(simTimDeInitCalls.size() == 1 && simTimDeInitCalls[0] == &regs);
	EXPECT(regs.CR1 == 0);
	EXPECT(otherRegs.CR1 == 1);
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the timer back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	TIMAdapterF4 tim(&regs, 84000000U);

	EXPECT(tim.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(tim.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(tim);

	EXPECT(tim.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(tim.SetPrescaler(10) == ResultStatus::ok);
	EXPECT(regs.PSC == 10);
}


// The hooks run in order: the before-hook first, with the timer still on, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	TIMAdapterF4 tim(&regs, 84000000U);
	EXPECT(tim.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);

	std::vector<int> order;
	std::size_t callsAtBefore = 99;
	std::size_t callsAtAfter = 99;
	tim.beforePeripheryDeinitialization = [&order, &callsAtBefore]() -> ResultStatus {
		order.push_back(1);
		callsAtBefore = simTimDeInitCalls.size();
		return ResultStatus::ok;
	};
	tim.afterPeripheryDeinitialization = [&order, &callsAtAfter]() -> ResultStatus {
		order.push_back(3);
		callsAtAfter = simTimDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(tim.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(callsAtBefore == 0);
	EXPECT(callsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the register is kept, nothing is reset, and the timer still works.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	TIMAdapterF4 tim(&regs, 84000000U);
	EXPECT(tim.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);
	regs.CR1 = 1;

	int afterCount = 0;
	tim.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	tim.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(tim.Deinitialization() == ResultStatus::busy);
	EXPECT(simTimDeInitCalls.empty());
	EXPECT(regs.CR1 == 1);
	EXPECT(afterCount == 0);
	EXPECT(tim.SetPrescaler(10) == ResultStatus::ok);
}


// When the LL reset returns ERROR, the call returns error, the after-hook does not run, and the timer stays initialized.
void TestLlErrorLeavesStateAndAfterHookAlone() {
	ResetCase();
	TIMAdapterF4 tim(&regs, 84000000U);
	EXPECT(tim.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);

	int afterCount = 0;
	tim.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	simTimDeInitFails = true;
	EXPECT(tim.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);
	EXPECT(tim.SetPrescaler(10) == ResultStatus::ok);
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its own timer.
// After an explicit Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetCase();
	{
		TIMAdapterF4 neverInitialized(&regs, 84000000U);
	}
	EXPECT(simTimDeInitCalls.empty());

	{
		TIMAdapterF4 initialized(&regs, 84000000U);
		EXPECT(initialized.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);
	}
	EXPECT(simTimDeInitCalls.size() == 1);
	EXPECT(simTimDeInitCalls.size() == 1 && simTimDeInitCalls[0] == &regs);

	simTimDeInitCalls.clear();
	{
		TIMAdapterF4 deinitialized(&regs, 84000000U);
		EXPECT(deinitialized.SetParameters(TIMAdapterF4::Parameters{}) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simTimDeInitCalls.clear();
	}
	EXPECT(simTimDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOwnInstanceOnly();
	TestOperationsRefusedUntilSetParameters();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestLlErrorLeavesStateAndAfterHookAlone();
	TestDestructorTurnsOwnPeripheryOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTimDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestTimDeinitializationF4: all checks passed\n");
	return 0;
}
