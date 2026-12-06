#include <VHAL.h>
#include <Stm32G4CompSim.h>
#include <Adapter/Port/STM32/G4/COMPAdapterG4.h>
#include <cstdio>
#include <cstring>


// Host tests of the G4 comparator adapter's Deinitialization(): LL_COMP_DeInit() resets the comparator alone, a locked comparator
// refuses with error and keeps its state, the EXTI line of the comparator is masked after the reset and no other line is touched,
// the hooks run in order, the operations that return a status refuse with noInit until SetParameters(), the trigger mode is
// applied again by the next SetParameters(), and the destructor deinitializes an initialized comparator only. The comparators are
// the shim's COMP1 and COMP2, because the EXTI line of a comparator is found from its instance.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCompAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCompAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class CompStateProbe: public COMPAdapterG4 {
public:
	CompStateProbe(COMP_TypeDef *comp): COMPAdapterG4(comp) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


COMPAdapterG4::Parameters ConfiguredParameters() {
	COMPAdapterG4::Parameters value;
	return value;
}


void ResetSimulation() {
	simCompDeInitCalls.clear();
	simSyscfgClockEnabled = true;
	simExti = SimExtiRegisters{};
	simComp1 = COMP_TypeDef{};
	simComp2 = COMP_TypeDef{};
}


// COMP1 uses LL_EXTI_LINE_21 and COMP2 uses LL_EXTI_LINE_22, both in the first bank.
void TestDeinitializationResetsOnlyOwnComparator() {
	ResetSimulation();
	CompStateProbe comp(COMP1);
	CompStateProbe neighbour(COMP2);
	EXPECT(comp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(neighbour.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT((simComp1.CSR & COMP_CSR_EN) != 0);
	EXPECT((simComp2.CSR & COMP_CSR_EN) != 0);
	simCompDeInitCalls.clear();

	EXPECT(comp.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simCompDeInitCalls.size(), 1);
	EXPECT(simCompDeInitCalls.size() == 1 && simCompDeInitCalls[0] == COMP1);
	EXPECT_EQ(simComp1.CSR, 0);
	EXPECT_EQ(simComp2.CSR & COMP_CSR_EN, COMP_CSR_EN);
	EXPECT(comp.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(neighbour.State() == IAdapter::PeripheryState::initialized);
}


// A locked comparator refuses the reset: the call returns error, the state stays initialized, the after-hook does not run, and
// neither the comparator register nor the EXTI line is touched.
void TestLockedComparatorReturnsErrorAndKeepsState() {
	ResetSimulation();
	CompStateProbe comp(COMP1);
	EXPECT(comp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	LL_COMP_Lock(COMP1);
	simExti.interrupt[0] = LL_EXTI_LINE_21;
	simExti.event[0] = LL_EXTI_LINE_21;
	int afterCount = 0;
	comp.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	COMP_TypeDef before = simComp1;

	EXPECT(comp.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(comp.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(simCompDeInitCalls.size(), 1);
	EXPECT(std::memcmp(&simComp1, &before, sizeof(COMP_TypeDef)) == 0);
	EXPECT_EQ(simExti.interrupt[0], LL_EXTI_LINE_21);
	EXPECT_EQ(simExti.event[0], LL_EXTI_LINE_21);
}


// The before-hook runs first, the reset second and the after-hook last, with the comparator off and its EXTI line masked. A failing
// before-hook changes nothing and no reset is requested.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetSimulation();
	CompStateProbe comp(COMP1);
	EXPECT(comp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	simExti.interrupt[0] = LL_EXTI_LINE_21;

	bool enabledInBefore = false;
	bool offAndMaskedInAfter = false;
	comp.beforePeripheryDeinitialization = [&enabledInBefore] () -> ResultStatus {
		enabledInBefore = (simComp1.CSR & COMP_CSR_EN) != 0;
		return ResultStatus::ok;
	};
	comp.afterPeripheryDeinitialization = [&offAndMaskedInAfter] () -> ResultStatus {
		offAndMaskedInAfter = (simComp1.CSR & COMP_CSR_EN) == 0 && (simExti.interrupt[0] & LL_EXTI_LINE_21) == 0;
		return ResultStatus::ok;
	};

	EXPECT(comp.Deinitialization() == ResultStatus::ok);
	EXPECT(enabledInBefore);
	EXPECT(offAndMaskedInAfter);

	ResetSimulation();
	CompStateProbe other(COMP2);
	EXPECT(other.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	simExti.interrupt[0] = LL_EXTI_LINE_22;
	uint32 before = simComp2.CSR;
	other.beforePeripheryDeinitialization = [] () -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(other.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simCompDeInitCalls.size(), 0);
	EXPECT_EQ(simComp2.CSR, before);
	EXPECT_EQ(simExti.interrupt[0], LL_EXTI_LINE_22);
	EXPECT(other.State() == IAdapter::PeripheryState::initialized);
}


// The EXTI line of this comparator is masked, and the line of the neighbour comparator is kept.
void TestOwnExtiLineIsMaskedAndNeighbourLineIsKept() {
	ResetSimulation();
	CompStateProbe comp(COMP1);
	CompStateProbe neighbour(COMP2);
	EXPECT(comp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(neighbour.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	simExti.interrupt[0] = LL_EXTI_LINE_21 | LL_EXTI_LINE_22;
	simExti.event[0] = LL_EXTI_LINE_21 | LL_EXTI_LINE_22;

	EXPECT(comp.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simExti.interrupt[0], LL_EXTI_LINE_22);
	EXPECT_EQ(simExti.event[0], LL_EXTI_LINE_22);
}


// After Deinitialization() every operation that returns a status refuses with noInit, and none of them writes the comparator or
// the EXTI line.
void TestStatusOperationsRefuseWithNoInitAndWriteNothing() {
	ResetSimulation();
	CompStateProbe comp(COMP1);
	EXPECT(comp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(comp.Deinitialization() == ResultStatus::ok);
	COMP_TypeDef before = simComp1;
	SimExtiRegisters extiBefore = simExti;

	EXPECT(comp.Enable() == ResultStatus::noInit);
	EXPECT(comp.Disable() == ResultStatus::noInit);
	EXPECT(comp.SetInputPlus(COMPAdapterG4::InputPlusOption(LL_COMP_INPUT_PLUS_IO1)) == ResultStatus::noInit);
	EXPECT(comp.SetInputMinus(COMPAdapterG4::InputMinusOption(LL_COMP_INPUT_MINUS_VREFINT)) == ResultStatus::noInit);
	EXPECT(comp.SetInputHysteresis(COMPAdapterG4::InputHysteresisOption(LL_COMP_HYSTERESIS_20MV)) == ResultStatus::noInit);
	EXPECT(comp.SetOutputPolarity(COMPAdapterG4::OutputPolarity::Inverted) == ResultStatus::noInit);
	EXPECT(comp.SetOutputBlankingSource(COMPAdapterG4::OutputBlankingSourceOption(LL_COMP_BLANKINGSRC_NONE)) == ResultStatus::noInit);
	EXPECT(comp.SetTriggerMode(COMPAdapterG4::TriggerMode::InterruptRising) == ResultStatus::noInit);

	EXPECT(std::memcmp(&simComp1, &before, sizeof(COMP_TypeDef)) == 0);
	EXPECT(simExti.interrupt[0] == extiBefore.interrupt[0] && simExti.event[0] == extiBefore.event[0]);
	EXPECT(simExti.rising[0] == extiBefore.rising[0] && simExti.falling[0] == extiBefore.falling[0]);
}


// A following SetParameters() returns ok, and the trigger mode of the parameters is applied again during Initialization(), which
// runs before the state is initialized. The operations work again.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetSimulation();
	CompStateProbe comp(COMP1);
	EXPECT(comp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(comp.Deinitialization() == ResultStatus::ok);

	COMPAdapterG4::Parameters again = ConfiguredParameters();
	again.triggerMode = COMPAdapterG4::TriggerMode::InterruptRising;
	EXPECT(comp.SetParameters(again) == ResultStatus::ok);
	EXPECT(comp.State() == IAdapter::PeripheryState::initialized);
	EXPECT((simComp1.CSR & COMP_CSR_EN) != 0);
	EXPECT((simExti.interrupt[0] & LL_EXTI_LINE_21) != 0);
	EXPECT(comp.SetInputMinus(COMPAdapterG4::InputMinusOption(LL_COMP_INPUT_MINUS_VREFINT)) == ResultStatus::ok);
	EXPECT(comp.SetTriggerMode(COMPAdapterG4::TriggerMode::None) == ResultStatus::ok);
	EXPECT((simExti.interrupt[0] & LL_EXTI_LINE_21) == 0);
}


// An initialized comparator is deinitialized by its destructor, and a never-initialized one is not. A comparator that was
// deinitialized before its destructor runs is not deinitialized again.
void TestDestructorDeinitializesInitializedComparatorOnly() {
	ResetSimulation();
	{
		CompStateProbe never(COMP1);
	}
	EXPECT_EQ(simCompDeInitCalls.size(), 0);

	{
		CompStateProbe initialized(COMP1);
		EXPECT(initialized.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	}
	EXPECT_EQ(simCompDeInitCalls.size(), 1);
	EXPECT(simCompDeInitCalls.size() == 1 && simCompDeInitCalls[0] == COMP1);
	EXPECT_EQ(simComp1.CSR, 0);

	{
		CompStateProbe deinitialized(COMP2);
		EXPECT(deinitialized.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simCompDeInitCalls.size(), 2);
}


}


int main() {
	TestDeinitializationResetsOnlyOwnComparator();
	TestLockedComparatorReturnsErrorAndKeepsState();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestOwnExtiLineIsMaskedAndNeighbourLineIsKept();
	TestStatusOperationsRefuseWithNoInitAndWriteNothing();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestDestructorDeinitializesInitializedComparatorOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestCompAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestCompAdapterG4: all checks passed\n");
	return 0;
}
