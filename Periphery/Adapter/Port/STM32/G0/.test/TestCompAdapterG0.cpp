#include <VHAL.h>
#include <Stm32G0CompSim.h>
#include <Adapter/Port/STM32/G0/COMPAdapterG0.h>
#include <cstdio>


// Host tests of the G0 comparator adapter's Deinitialization(). The register model of COMP1 and COMP2 and of their EXTI lines is in
// shim/Stm32G0CompSim.h. The checks are: the window bits of the pair keep their values, and the other comparator is untouched; a
// locked comparator refuses with error and nothing changed; LL_COMP_DeInit is never called; a failing before-hook changes nothing;
// the hooks run around the call; the operations return noInit until SetParameters(), which applies the trigger mode again; and the
// destructor turns off only an initialized comparator.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestCompAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestCompAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


const uint32 WindowMask = COMP_CSR_WINMODE | COMP_CSR_WINOUT;


void ResetCase() {
	simComp1 = COMP_TypeDef();
	simComp2 = COMP_TypeDef();
	simCompDeInitCalls.clear();
	simExti = SimExtiRegisters();
	simSyscfgClock = LL_APB2_GRP1_PERIPH_SYSCFG;
}


// A probe reads the state that the port keeps.
class CompProbe : public COMPAdapterG0 {
public:
	CompProbe(COMP_TypeDef *comp): COMPAdapterG0(comp) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// A running comparator on an interrupt on its rising edge. SetParameters() starts it.
void StartComparator(CompProbe &comp) {
	COMPAdapterG0::Parameters parameters;
	parameters.inputPlus = COMPAdapterG0::InputPlus::IO1;
	parameters.inputMinus = COMPAdapterG0::InputMinus::VRefInt;
	parameters.inputHysteresis = COMPAdapterG0::InputHysteresis::None;
	parameters.outputBlankingSource = COMPAdapterG0::OutputBlankingSource::None;
	parameters.triggerMode = COMPAdapterG0::TriggerMode::InterruptRising;
	comp.SetParameters(parameters);
}


// The window bits of the pair belong to the pair, so the tests set them as the BSP does, and Deinitialization() keeps them. The
// other comparator of the pair keeps every bit it had, and its EXTI line keeps its interrupt.
void TestDeinitializationKeepsWindowBitsAndTheOtherComparator() {
	ResetCase();
	CompProbe comp1(COMP1);
	CompProbe comp2(COMP2);
	StartComparator(comp1);
	StartComparator(comp2);
	simComp1.CSR |= WindowMask;
	uint32 comp2Before = simComp2.CSR;

	EXPECT((simComp1.CSR & WindowMask) == WindowMask);
	EXPECT(LL_COMP_IsEnabled(COMP1) != 0);

	EXPECT(comp1.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simComp1.CSR, WindowMask);
	EXPECT(simCompDeInitCalls.empty());
	EXPECT(LL_EXTI_IsEnabledIT_0_31(LL_EXTI_LINE_17) == 0);
	EXPECT(comp1.State() == IAdapter::PeripheryState::deinitialized);

	EXPECT_EQ(simComp2.CSR, comp2Before);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(LL_EXTI_LINE_18) != 0);
	EXPECT(comp2.State() == IAdapter::PeripheryState::initialized);
}


// A locked comparator refuses as LL_COMP_DeInit does: error, with the CSR, the EXTI line and the state unchanged, and no after-hook.
void TestLockedComparatorRefusesWithNothingChanged() {
	ResetCase();
	CompProbe comp(COMP1);
	StartComparator(comp);
	simComp1.CSR |= COMP_CSR_LOCK;
	uint32 csrBefore = simComp1.CSR;
	int afterHookCalls = 0;
	comp.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		afterHookCalls++;
		return ResultStatus::ok;
	};

	EXPECT(comp.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(simComp1.CSR, csrBefore);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(LL_EXTI_LINE_17) != 0);
	EXPECT(comp.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(afterHookCalls, 0);
	EXPECT(simCompDeInitCalls.empty());
}


// A failing before-hook stops the call: the comparator keeps running, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	CompProbe comp(COMP1);
	StartComparator(comp);
	uint32 csrBefore = simComp1.CSR;
	comp.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(comp.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simComp1.CSR, csrBefore);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(LL_EXTI_LINE_17) != 0);
	EXPECT(simCompDeInitCalls.empty());
	EXPECT(comp.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the comparator still enabled, and the after-hook sees it off and the state deinitialized.
void TestHooksRunAroundTheComparatorOff() {
	ResetCase();
	CompProbe comp(COMP1);
	StartComparator(comp);
	bool enabledSeenByBeforeHook = false;
	// The after hook writes two flags into one struct, and its lambda captures that struct and the adapter: two pointers, which a Callback::Function holds.
	struct AfterHookFlags {
		bool enabled = true;
		bool deinitialized = false;
	};
	AfterHookFlags afterFlags;
	bool& enabledSeenByAfterHook = afterFlags.enabled;
	bool& deinitializedSeenByAfterHook = afterFlags.deinitialized;
	comp.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		enabledSeenByBeforeHook = LL_COMP_IsEnabled(COMP1) != 0;
		return ResultStatus::ok;
	};
	comp.afterPeripheryDeinitialization = [&afterFlags, &comp]() -> ResultStatus {
		afterFlags.enabled = LL_COMP_IsEnabled(COMP1) != 0;
		afterFlags.deinitialized = comp.State() == IAdapter::PeripheryState::deinitialized;
		return ResultStatus::ok;
	};

	EXPECT(comp.Deinitialization() == ResultStatus::ok);
	EXPECT(enabledSeenByBeforeHook);
	EXPECT(!enabledSeenByAfterHook);
	EXPECT(deinitializedSeenByAfterHook);
}


// After the call every operation that returns a status refuses with noInit and changes nothing. SetParameters() then starts the
// comparator again, and its trigger mode is applied: the interrupt of the line is enabled again.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	CompProbe comp(COMP1);
	StartComparator(comp);
	EXPECT(comp.Deinitialization() == ResultStatus::ok);
	uint32 csrBefore = simComp1.CSR;
	uint32 imrBefore = simExti.IMR1;

	EXPECT(comp.Enable() == ResultStatus::noInit);
	EXPECT(comp.Disable() == ResultStatus::noInit);
	EXPECT(comp.SetInputPlus(COMPAdapterG0::InputPlus::IO2) == ResultStatus::noInit);
	EXPECT(comp.SetInputMinus(COMPAdapterG0::InputMinus::IO1) == ResultStatus::noInit);
	EXPECT(comp.SetInputHysteresis(COMPAdapterG0::InputHysteresis::High) == ResultStatus::noInit);
	EXPECT(comp.SetOutputPolarity(COMPAdapterG0::OutputPolarity::Inverted) == ResultStatus::noInit);
	EXPECT(comp.SetOutputBlankingSource(COMPAdapterG0::OutputBlankingSource::Timer1OutputCompare4) == ResultStatus::noInit);
	EXPECT(comp.SetTriggerMode(COMPAdapterG0::TriggerMode::EventRising) == ResultStatus::noInit);
	EXPECT_EQ(simComp1.CSR, csrBefore);
	EXPECT_EQ(simExti.IMR1, imrBefore);

	StartComparator(comp);
	EXPECT(comp.State() == IAdapter::PeripheryState::initialized);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(LL_EXTI_LINE_17) != 0);
	EXPECT(comp.SetInputPlus(COMPAdapterG0::InputPlus::IO2) == ResultStatus::ok);
	EXPECT(comp.Disable() == ResultStatus::ok);
	EXPECT(LL_COMP_IsEnabled(COMP1) == 0);
}


// A never-initialized comparator's destructor does nothing. An initialized one's destructor turns it off and its EXTI interrupt.
void TestDestructorTurnsOffOnlyAnInitializedComparator() {
	ResetCase();
	{
		CompProbe never(COMP2);
		EXPECT(never.State() == IAdapter::PeripheryState::notInitialized);
	}
	EXPECT(simCompDeInitCalls.empty());
	EXPECT_EQ(simComp2.CSR, 0);

	{
		CompProbe comp(COMP1);
		StartComparator(comp);
		EXPECT(LL_COMP_IsEnabled(COMP1) != 0);
	}
	EXPECT(simCompDeInitCalls.empty());
	EXPECT(LL_COMP_IsEnabled(COMP1) == 0);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(LL_EXTI_LINE_17) == 0);
}


} // namespace


int main() {
	TestDeinitializationKeepsWindowBitsAndTheOtherComparator();
	TestLockedComparatorRefusesWithNothingChanged();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunAroundTheComparatorOff();
	TestOperationsReturnNoInitUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedComparator();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 COMP checks passed\n");
	return 0;
}
