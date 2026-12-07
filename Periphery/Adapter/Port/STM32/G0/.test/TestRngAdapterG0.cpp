#include <VHAL.h>
#include <Stm32G0RngSim.h>
#include <Adapter/Port/STM32/G0/RNGAdapterG0.h>
#include <array>
#include <span>
#include <cstdio>


// Host tests of the G0 RNG adapter's Deinitialization(). The register model of the RNG and of the AHB1 clock and reset bits is in
// shim/Stm32G0RngSim.h. The checks are: LL_RNG_DeInit pulses the RNG's own reset bit and no other, and the clock and the other bits
// stay as they were; a failing before-hook changes nothing; an instance that the LL call refuses keeps its state; the hooks run
// around the call; Read() and Fill() return noInit until SetParameters(); and the destructor turns off only an initialized RNG.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRngAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRngAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The other AHB1 clock that the test keeps on: the DMA1 bit, which the RNG adapter must never touch.
const uint32 OtherClockBit = LL_AHB1_GRP1_PERIPH_DMA1;


void ResetCase() {
	simRng = RNG_TypeDef();
	simRngOther = RNG_TypeDef();
	simRcc = RCC_TypeDef();
	simRcc.AHBENR = LL_AHB1_GRP1_PERIPH_RNG | OtherClockBit;
	simRngDeInitCalls.clear();
	simAhb1ResetPulses = 0;
}


// A probe reads the state that the port keeps.
class RngProbe : public RNGAdapterG0 {
public:
	RngProbe(RNG_TypeDef *rng): RNGAdapterG0(rng) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// A running generator: SetParameters() starts it, and a word is ready in DR.
void StartGenerator(RngProbe &rng) {
	RNGAdapterG0::Parameters parameters;
	rng.SetParameters(parameters);
}


// Deinitialization() pulses the RNG's own reset bit and nothing else: the other clock stays on, and the other reset bit is not
// pulsed. The generator stops, and its state is deinitialized.
void TestDeinitializationPulsesOnlyTheRngReset() {
	ResetCase();
	RngProbe rng(RNG);
	StartGenerator(rng);
	EXPECT((simRng.CR & RNG_CR_RNGEN) != 0);
	uint32 clockBefore = simRcc.AHBENR;

	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simAhb1ResetPulses, LL_AHB1_GRP1_PERIPH_RNG);
	EXPECT_EQ(simRngDeInitCalls.size(), 1);
	EXPECT(simRngDeInitCalls.size() == 1 && simRngDeInitCalls[0] == RNG);
	EXPECT_EQ(simRng.CR & RNG_CR_RNGEN, 0);
	EXPECT_EQ(simRcc.AHBENR, clockBefore);
	EXPECT(rng.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call: the generator keeps running, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	RngProbe rng(RNG);
	StartGenerator(rng);
	uint32 crBefore = simRng.CR;
	rng.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(rng.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simRng.CR, crBefore);
	EXPECT_EQ(simAhb1ResetPulses, 0);
	EXPECT(simRngDeInitCalls.empty());
	EXPECT(rng.State() == IAdapter::PeripheryState::initialized);
}


// A failing LL call (an instance the vendor call refuses) returns error, and the state and the after-hook are left alone.
void TestLlRefusalReturnsErrorAndKeepsTheState() {
	ResetCase();
	RngProbe rng(&simRngOther);
	StartGenerator(rng);
	simRngOther.SR |= RNG_SR_DRDY;
	simRngOther.DR = 0x12345678U;
	int afterHookCalls = 0;
	rng.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		afterHookCalls++;
		return ResultStatus::ok;
	};

	EXPECT(rng.Deinitialization() == ResultStatus::error);
	EXPECT(rng.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(afterHookCalls, 0);
	EXPECT_EQ(simAhb1ResetPulses, 0);

	Result<uint32> word = rng.Read();
	EXPECT(word.IsOk());
	EXPECT_EQ(word.Value(), 0x12345678U);
}


// The before-hook sees the generator running, and the after-hook sees it off and the state deinitialized.
void TestHooksRunAroundTheCall() {
	ResetCase();
	RngProbe rng(RNG);
	StartGenerator(rng);
	bool runningSeenByBeforeHook = false;
	// The after hook writes two flags into one struct, and its lambda captures that struct and the generator: two pointers, which a Callback::Function holds.
	struct AfterHookFlags {
		bool running = true;
		bool deinitialized = false;
	};
	AfterHookFlags afterFlags;
	bool& runningSeenByAfterHook = afterFlags.running;
	bool& deinitializedSeenByAfterHook = afterFlags.deinitialized;
	rng.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		runningSeenByBeforeHook = (simRng.CR & RNG_CR_RNGEN) != 0;
		return ResultStatus::ok;
	};
	rng.afterPeripheryDeinitialization = [&afterFlags, &rng]() -> ResultStatus {
		afterFlags.running = (simRng.CR & RNG_CR_RNGEN) != 0;
		afterFlags.deinitialized = rng.State() == IAdapter::PeripheryState::deinitialized;
		return ResultStatus::ok;
	};

	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	EXPECT(runningSeenByBeforeHook);
	EXPECT(!runningSeenByAfterHook);
	EXPECT(deinitializedSeenByAfterHook);
}


// After the call Read() and Fill() return noInit. SetParameters() starts the generator again, and the words come back.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	RngProbe rng(RNG);
	StartGenerator(rng);
	EXPECT(rng.Deinitialization() == ResultStatus::ok);

	Result<uint32> refused = rng.Read();
	EXPECT(refused.IsErr());
	EXPECT(refused.Error() == ResultStatus::noInit);

	std::array<uint8, 4> bytes = { 0, 0, 0, 0 };
	EXPECT(rng.Fill(std::span<uint8>(bytes)) == ResultStatus::noInit);

	RNGAdapterG0::Parameters parameters;
	EXPECT(rng.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(rng.State() == IAdapter::PeripheryState::initialized);

	simRng.SR |= RNG_SR_DRDY;
	simRng.DR = 0x0BADF00DU;
	Result<uint32> word = rng.Read();
	EXPECT(word.IsOk());
	EXPECT_EQ(word.Value(), 0x0BADF00DU);
}


// A never-initialized RNG's destructor does nothing. An initialized one's destructor resets the RNG's own bit and nothing else.
void TestDestructorTurnsOffOnlyAnInitializedRng() {
	ResetCase();
	{
		RngProbe never(RNG);
		EXPECT(never.State() == IAdapter::PeripheryState::notInitialized);
	}
	EXPECT(simRngDeInitCalls.empty());
	EXPECT_EQ(simAhb1ResetPulses, 0);

	{
		RngProbe rng(RNG);
		StartGenerator(rng);
	}
	EXPECT_EQ(simRngDeInitCalls.size(), 1);
	EXPECT_EQ(simAhb1ResetPulses, LL_AHB1_GRP1_PERIPH_RNG);
	EXPECT_EQ(simRng.CR & RNG_CR_RNGEN, 0);
}


} // namespace


int main() {
	TestDeinitializationPulsesOnlyTheRngReset();
	TestFailingBeforeHookChangesNothing();
	TestLlRefusalReturnsErrorAndKeepsTheState();
	TestHooksRunAroundTheCall();
	TestOperationsReturnNoInitUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedRng();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 RNG checks passed\n");
	return 0;
}
