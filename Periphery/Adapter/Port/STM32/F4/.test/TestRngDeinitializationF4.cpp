#include <VHAL.h>
#include <Stm32F4RngSim.h>
#include <Adapter/Port/STM32/F4/RNGAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 RNG Deinitialization(). The reset is LL_RNG_DeInit, which pulses the RNG's own AHB2 reset bit. The register
// model and the LL_RNG_DeInit record are in shim/Stm32F4RngSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRngDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The reset bit of another peripheral on AHB2 (OTG FS). The reset of the RNG must leave it set.
constexpr uint32 otgFsResetBit = 1U << 7;


// The RNG is clocked, and the OTG FS reset bit is set by someone else.
void ResetShim() {
	simRng = RNG_TypeDef{};
	simRcc.AHB2ENR = RCC_AHB2ENR_RNGEN;
	simRcc.AHB2RSTR = otgFsResetBit;
	simRngDeInitCalls.clear();
	simRngDeInitFails = false;
}


// Makes the next Read() find a word: the data-ready flag is set and DR holds the value.
void OfferWord(uint32 value) {
	simRng.SR |= RNG_SR_DRDY;
	simRng.DR = value;
}


// Every operation that returns a status, through the contract's wrappers and the port's Read(), as the caller reaches them.
void ExpectAllOperationsRefused(RNGAdapterF4& rng) {
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(rng.Read().IsErr());
	EXPECT(rng.Read().Error() == ResultStatus::noInit);
	EXPECT(rng.Fill(buffer) == ResultStatus::noInit);
}


// The call pulses the RNG's own reset bit, and the other bit of AHB2 keeps its value. The RNG's registers return to reset.
void TestDeinitializationPulsesOwnResetBitOnly() {
	ResetShim();
	RNGAdapterF4 rng(RNG);

	EXPECT(rng.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT((simRng.CR & RNG_CR_RNGEN) != 0);

	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	EXPECT(simRngDeInitCalls.size() == 1);
	EXPECT(simRngDeInitCalls.size() == 1 && simRngDeInitCalls[0] == RNG);
	EXPECT(simRcc.AHB2RSTR == otgFsResetBit);
	EXPECT(simRng.CR == 0);
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the RNG back.
void TestOperationsRefusedUntilSetParameters() {
	ResetShim();
	RNGAdapterF4 rng(RNG);

	EXPECT(rng.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(rng);

	EXPECT(rng.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);
	OfferWord(0xA5A5A5A5);
	EXPECT(rng.Read().IsOk());
	EXPECT(rng.Read().Value() == 0xA5A5A5A5);
}


// The hooks run in order: the before-hook first, with the RNG still on, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetShim();
	RNGAdapterF4 rng(RNG);
	EXPECT(rng.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);

	std::vector<int> order;
	// The before hook writes two values into one struct, which its lambda captures with the vector: two pointers, which a Callback::Function holds.
	struct BeforeHookValues {
		std::size_t callsAtBefore = 99;
		bool enabledAtBefore = false;
	};
	BeforeHookValues values;
	std::size_t& callsAtBefore = values.callsAtBefore;
	std::size_t callsAtAfter = 99;
	bool& enabledAtBefore = values.enabledAtBefore;
	rng.beforePeripheryDeinitialization = [&order, &values]() -> ResultStatus {
		order.push_back(1);
		values.callsAtBefore = simRngDeInitCalls.size();
		values.enabledAtBefore = (simRng.CR & RNG_CR_RNGEN) != 0;
		return ResultStatus::ok;
	};
	rng.afterPeripheryDeinitialization = [&order, &callsAtAfter]() -> ResultStatus {
		order.push_back(3);
		callsAtAfter = simRngDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(callsAtBefore == 0);
	EXPECT(enabledAtBefore);
	EXPECT(callsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the RNG is not reset, and it still returns words.
void TestFailingBeforeHookChangesNothing() {
	ResetShim();
	RNGAdapterF4 rng(RNG);
	EXPECT(rng.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);
	uint32 crBefore = simRng.CR;

	int afterCount = 0;
	rng.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	rng.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(rng.Deinitialization() == ResultStatus::busy);
	EXPECT(simRngDeInitCalls.empty());
	EXPECT(simRng.CR == crBefore);
	EXPECT(afterCount == 0);

	OfferWord(0x1234);
	EXPECT(rng.Read().IsOk());
	EXPECT(rng.Read().Value() == 0x1234);
}


// When the LL reset returns ERROR, the call returns error, the after-hook does not run, and the RNG still returns words.
void TestLlErrorLeavesStateAndAfterHookAlone() {
	ResetShim();
	RNGAdapterF4 rng(RNG);
	EXPECT(rng.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);

	int afterCount = 0;
	rng.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	simRngDeInitFails = true;
	EXPECT(rng.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);

	OfferWord(0x5678);
	EXPECT(rng.Read().IsOk());
	EXPECT(rng.Read().Value() == 0x5678);
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets the RNG. After an explicit
// Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetShim();
	{
		RNGAdapterF4 neverInitialized(RNG);
	}
	EXPECT(simRngDeInitCalls.empty());

	{
		RNGAdapterF4 initialized(RNG);
		EXPECT(initialized.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);
	}
	EXPECT(simRngDeInitCalls.size() == 1);
	EXPECT(simRngDeInitCalls.size() == 1 && simRngDeInitCalls[0] == RNG);
	EXPECT(simRcc.AHB2RSTR == otgFsResetBit);

	simRngDeInitCalls.clear();
	{
		RNGAdapterF4 deinitialized(RNG);
		EXPECT(deinitialized.SetParameters(RNGAdapterF4::Parameters{}) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simRngDeInitCalls.clear();
	}
	EXPECT(simRngDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationPulsesOwnResetBitOnly();
	TestOperationsRefusedUntilSetParameters();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestLlErrorLeavesStateAndAfterHookAlone();
	TestDestructorTurnsOwnPeripheryOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRngDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRngDeinitializationF4: all checks passed\n");
	return 0;
}
