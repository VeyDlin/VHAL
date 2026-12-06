#include <VHAL.h>
#include <Stm32G4RngSim.h>
#include <Adapter/Port/STM32/G4/RNGAdapterG4.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 RNG adapter's Deinitialization(). The reset is LL_RNG_DeInit, which pulses the RNG's own AHB2 reset bit.
// The reset bit of GPIOA, which is on the same register, must stay as it was. The register model and the LL_RNG_DeInit record are
// in shim/Stm32G4RngSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRngDeinitializationG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class RngStateProbe: public RNGAdapterG4 {
public:
	RngStateProbe(RNG_TypeDef *rng): RNGAdapterG4(rng) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// The RNG is clocked, its registers hold no value, and the GPIOA reset bit is set by someone else.
void ResetCase() {
	simRng = RNG_TypeDef{};
	simRcc.AHB2ENR = RCC_AHB2ENR_RNGEN;
	simRcc.AHB2RSTR = RCC_AHB2RSTR_GPIOARST;
	simRngDeInitCalls.clear();
	simRngDeInitFails = false;
}


// Makes the next Read() find a word: the data-ready flag is set and DR holds the value.
void OfferWord(uint32 value) {
	simRng.SR |= RNG_SR_DRDY;
	simRng.DR = value;
}


// Every operation that returns a status, through the contract's wrappers and the port's Read(), as the caller reaches them.
void ExpectAllOperationsRefused(RNGAdapterG4& rng) {
	uint8 buffer[4] = { 0, 0, 0, 0 };

	EXPECT(rng.Read().IsErr());
	EXPECT(rng.Read().Error() == ResultStatus::noInit);
	EXPECT(rng.Fill(buffer) == ResultStatus::noInit);
}


// The call pulses the RNG's own reset bit, and the GPIOA reset bit keeps its value. The RNG's registers return to reset.
void TestDeinitializationPulsesOwnResetBitOnly() {
	ResetCase();
	RngStateProbe rng(RNG);

	EXPECT(rng.SetParameters(RNGAdapterG4::Parameters{}) == ResultStatus::ok);
	EXPECT((simRng.CR & RNG_CR_RNGEN) != 0);

	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	EXPECT(simRngDeInitCalls.size() == 1);
	EXPECT(simRngDeInitCalls.size() == 1 && simRngDeInitCalls[0] == RNG);
	EXPECT(simRcc.AHB2RSTR == RCC_AHB2RSTR_GPIOARST);
	EXPECT(simRcc.AHB2ENR == RCC_AHB2ENR_RNGEN);
	EXPECT(simRng.CR == 0);
	EXPECT(rng.State() == IAdapter::PeripheryState::deinitialized);
}


// After the call every operation that returns a status returns noInit. A following SetParameters() brings the RNG back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	RngStateProbe rng(RNG);
	EXPECT(rng.SetParameters(RNGAdapterG4::Parameters{}) == ResultStatus::ok);
	EXPECT(rng.Deinitialization() == ResultStatus::ok);

	ExpectAllOperationsRefused(rng);

	EXPECT(rng.SetParameters(RNGAdapterG4::Parameters{}) == ResultStatus::ok);
	EXPECT(rng.State() == IAdapter::PeripheryState::initialized);
	OfferWord(0x12345678U);
	Result<uint32> word = rng.Read();
	EXPECT(word.IsOk());
	EXPECT(word.Value() == 0x12345678U);
}


// A refused reset returns error and keeps the adapter initialized: the after-hook does not run, and the word still reads.
void TestRefusedResetReturnsErrorAndKeepsState() {
	ResetCase();
	RngStateProbe rng(RNG);
	EXPECT(rng.SetParameters(RNGAdapterG4::Parameters{}) == ResultStatus::ok);
	int afterCalls = 0;
	rng.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};
	simRngDeInitFails = true;

	EXPECT(rng.Deinitialization() == ResultStatus::error);
	EXPECT(afterCalls == 0);
	EXPECT(rng.State() == IAdapter::PeripheryState::initialized);
	OfferWord(0x0BADF00DU);
	EXPECT(rng.Read().IsOk());

	simRngDeInitFails = false;
	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	EXPECT(afterCalls == 1);
}


// The hooks run in order around the reset. A failing before-hook changes nothing: no reset is requested and the registers stay.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetCase();
	RngStateProbe rng(RNG);
	EXPECT(rng.SetParameters(RNGAdapterG4::Parameters{}) == ResultStatus::ok);

	std::vector<int> order;
	std::size_t resetsSeenByAfter = 42;
	rng.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	rng.afterPeripheryDeinitialization = [&order, &resetsSeenByAfter]() -> ResultStatus {
		order.push_back(3);
		resetsSeenByAfter = simRngDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(rng.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(resetsSeenByAfter == 1);

	ResetCase();
	RngStateProbe other(RNG);
	EXPECT(other.SetParameters(RNGAdapterG4::Parameters{}) == ResultStatus::ok);
	RNG_TypeDef before = simRng;
	other.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	EXPECT(other.Deinitialization() == ResultStatus::busy);
	EXPECT(simRngDeInitCalls.size() == 0);
	EXPECT(simRng.CR == before.CR);
	EXPECT(other.State() == IAdapter::PeripheryState::initialized);
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its RNG once.
void TestDestructorDeinitializesInitializedAdapterOnly() {
	ResetCase();
	{
		RngStateProbe never(RNG);
	}
	EXPECT(simRngDeInitCalls.size() == 0);

	{
		RngStateProbe initialized(RNG);
		EXPECT(initialized.SetParameters(RNGAdapterG4::Parameters{}) == ResultStatus::ok);
	}
	EXPECT(simRngDeInitCalls.size() == 1);
	EXPECT(simRng.CR == 0);
	EXPECT(simRcc.AHB2RSTR == RCC_AHB2RSTR_GPIOARST);
}


}


int main() {
	TestDeinitializationPulsesOwnResetBitOnly();
	TestOperationsRefusedUntilSetParameters();
	TestRefusedResetReturnsErrorAndKeepsState();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestDestructorDeinitializesInitializedAdapterOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRngDeinitializationG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRngDeinitializationG4: all checks passed\n");
	return 0;
}
