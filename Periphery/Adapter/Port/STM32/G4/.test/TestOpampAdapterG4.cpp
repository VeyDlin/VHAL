#include <VHAL.h>
#include <Stm32G4OpampSim.h>
#include <Adapter/Port/STM32/G4/OPAMPAdapterG4.h>
#include <cstdio>
#include <cstring>


// Host tests of the G4 OPAMP adapter's Deinitialization(): LL_OPAMP_DeInit() resets the amplifier alone, a locked amplifier refuses
// with error and keeps its state, the SYSCFG clock must be on, the hooks run in order, the operations that return a status refuse
// with noInit until SetParameters(), SetParameters() works again, and the destructor deinitializes an initialized amplifier only.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestOpampAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestOpampAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class OpampStateProbe: public OPAMPAdapterG4 {
public:
	OpampStateProbe(OPAMP_TypeDef *opamp): OPAMPAdapterG4(opamp) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


OPAMPAdapterG4::Parameters ConfiguredParameters() {
	OPAMPAdapterG4::Parameters value;
	return value;
}


void ResetSimulation() {
	simOpampDeInitCalls.clear();
	simSyscfgClockEnabled = true;
	simOpamp1 = OPAMP_TypeDef{};
	simOpamp2 = OPAMP_TypeDef{};
}


// The reset clears the amplifier it was given and no other. The neighbour keeps its enable.
void TestDeinitializationResetsOnlyOwnInstance() {
	ResetSimulation();
	OpampStateProbe amp(OPAMP1);
	OpampStateProbe neighbour(OPAMP2);
	EXPECT(amp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(neighbour.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(amp.Enable() == ResultStatus::ok);
	EXPECT(neighbour.Enable() == ResultStatus::ok);
	simOpampDeInitCalls.clear();

	EXPECT(amp.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simOpampDeInitCalls.size(), 1);
	EXPECT(simOpampDeInitCalls.size() == 1 && simOpampDeInitCalls[0] == OPAMP1);
	EXPECT_EQ(simOpamp1.CSR, 0);
	EXPECT_EQ(simOpamp2.CSR & OPAMP_CSR_OPAMPxEN, OPAMP_CSR_OPAMPxEN);
	EXPECT(amp.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(neighbour.State() == IAdapter::PeripheryState::initialized);
}


// A locked amplifier refuses the reset: the call returns error, the state stays initialized, the after-hook does not run, and the
// register is unchanged.
void TestLockedAmplifierReturnsErrorAndKeepsState() {
	ResetSimulation();
	OpampStateProbe amp(OPAMP1);
	EXPECT(amp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(amp.Enable() == ResultStatus::ok);
	simOpamp1.CSR |= OPAMP_CSR_LOCK;
	int afterCount = 0;
	amp.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	OPAMP_TypeDef before = simOpamp1;

	EXPECT(amp.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(afterCount, 0);
	EXPECT(amp.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(simOpampDeInitCalls.size(), 1);
	EXPECT(std::memcmp(&simOpamp1, &before, sizeof(OPAMP_TypeDef)) == 0);
}


// The reset needs the SYSCFG clock, which the registers sit behind. With the clock off the call returns notReady, makes no reset
// call, and leaves the state alone. With the clock back on the call succeeds.
void TestClockOffReturnsNotReadyWithoutReset() {
	ResetSimulation();
	OpampStateProbe amp(OPAMP1);
	EXPECT(amp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	simOpampDeInitCalls.clear();
	simSyscfgClockEnabled = false;

	EXPECT(amp.Deinitialization() == ResultStatus::notReady);
	EXPECT_EQ(simOpampDeInitCalls.size(), 0);
	EXPECT(amp.State() == IAdapter::PeripheryState::initialized);

	simSyscfgClockEnabled = true;
	EXPECT(amp.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simOpampDeInitCalls.size(), 1);
}


// The before-hook runs first, the reset second and the after-hook last. A failing before-hook changes nothing and no reset is
// requested.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetSimulation();
	OpampStateProbe amp(OPAMP1);
	EXPECT(amp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(amp.Enable() == ResultStatus::ok);

	bool enabledInBefore = false;
	bool offInAfter = false;
	amp.beforePeripheryDeinitialization = [&enabledInBefore] () -> ResultStatus {
		enabledInBefore = (simOpamp1.CSR & OPAMP_CSR_OPAMPxEN) != 0;
		return ResultStatus::ok;
	};
	amp.afterPeripheryDeinitialization = [&offInAfter] () -> ResultStatus {
		offInAfter = (simOpamp1.CSR & OPAMP_CSR_OPAMPxEN) == 0;
		return ResultStatus::ok;
	};

	EXPECT(amp.Deinitialization() == ResultStatus::ok);
	EXPECT(enabledInBefore);
	EXPECT(offInAfter);

	ResetSimulation();
	OpampStateProbe other(OPAMP2);
	EXPECT(other.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(other.Enable() == ResultStatus::ok);
	uint32 before = simOpamp2.CSR;
	other.beforePeripheryDeinitialization = [] () -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(other.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simOpampDeInitCalls.size(), 0);
	EXPECT_EQ(simOpamp2.CSR, before);
	EXPECT(other.State() == IAdapter::PeripheryState::initialized);
}


// After Deinitialization() every operation that returns a status refuses with noInit, and none of them writes the register.
void TestStatusOperationsRefuseWithNoInitAndWriteNothing() {
	ResetSimulation();
	OpampStateProbe amp(OPAMP1);
	EXPECT(amp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(amp.Deinitialization() == ResultStatus::ok);
	OPAMP_TypeDef before = simOpamp1;

	EXPECT(amp.Enable() == ResultStatus::noInit);
	EXPECT(amp.Disable() == ResultStatus::noInit);
	EXPECT(amp.SetGain(OPAMPAdapterG4::GainOption(LL_OPAMP_PGA_GAIN_16_OR_MINUS_15)) == ResultStatus::noInit);
	EXPECT(amp.Calibrate() == ResultStatus::noInit);

	EXPECT(std::memcmp(&simOpamp1, &before, sizeof(OPAMP_TypeDef)) == 0);
}


// A following SetParameters() returns ok, the state is initialized again, and the amplifier can be enabled.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetSimulation();
	OpampStateProbe amp(OPAMP1);
	EXPECT(amp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(amp.Deinitialization() == ResultStatus::ok);

	EXPECT(amp.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(amp.State() == IAdapter::PeripheryState::initialized);
	EXPECT(amp.Enable() == ResultStatus::ok);
	EXPECT((simOpamp1.CSR & OPAMP_CSR_OPAMPxEN) != 0);
}


// An initialized amplifier is deinitialized by its destructor, and a never-initialized one is not. An amplifier that was
// deinitialized before its destructor runs is not deinitialized again.
void TestDestructorDeinitializesInitializedAmplifierOnly() {
	ResetSimulation();
	{
		OpampStateProbe never(OPAMP1);
	}
	EXPECT_EQ(simOpampDeInitCalls.size(), 0);

	{
		OpampStateProbe initialized(OPAMP1);
		EXPECT(initialized.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	}
	EXPECT_EQ(simOpampDeInitCalls.size(), 1);
	EXPECT(simOpampDeInitCalls.size() == 1 && simOpampDeInitCalls[0] == OPAMP1);

	{
		OpampStateProbe deinitialized(OPAMP2);
		EXPECT(deinitialized.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(simOpampDeInitCalls.size(), 2);
}


}


int main() {
	TestDeinitializationResetsOnlyOwnInstance();
	TestLockedAmplifierReturnsErrorAndKeepsState();
	TestClockOffReturnsNotReadyWithoutReset();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestStatusOperationsRefuseWithNoInitAndWriteNothing();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestDestructorDeinitializesInitializedAmplifierOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestOpampAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestOpampAdapterG4: all checks passed\n");
	return 0;
}
