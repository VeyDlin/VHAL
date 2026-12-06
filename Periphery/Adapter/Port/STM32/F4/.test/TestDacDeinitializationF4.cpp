#include <VHAL.h>
#include <Stm32F4DacSim.h>
#include <Stm32F4DmaSim.h>
#include <Adapter/Port/STM32/F4/DACAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 DAC Deinitialization(). It turns its own channel off and leaves the other channel and the DAC's
// registers alone. The register model is in shim/Stm32F4DacSim.h.


namespace {


int failureCount = 0;

DAC_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDacDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The control bits of both channels, as the register model names them.
constexpr uint32 channel1Bits = DAC_CR_EN1 | DAC_CR_TEN1 | DAC_CR_DMAEN1 | DAC_CR_DMAUDRIE1;
constexpr uint32 channel2Bits = DAC_CR_EN2 | DAC_CR_TEN2 | DAC_CR_DMAEN2 | DAC_CR_DMAUDRIE2;


void ResetCase() {
	SimDacResetModel();
	regs = DAC_TypeDef();
}


// Every operation that returns a status, as the caller reaches it.
void ExpectAllOperationsRefused(DACAdapterF4& dac) {
	uint16 samples[2] = { 0, 0 };

	EXPECT(dac.Write(0x123) == ResultStatus::noInit);
	EXPECT(dac.Enable() == ResultStatus::noInit);
	EXPECT(dac.Disable() == ResultStatus::noInit);
	EXPECT(dac.WriteContinuous(samples, 2) == ResultStatus::noInit);
	EXPECT(dac.StopDMA() == ResultStatus::noInit);
}


// The call turns this channel's enable, trigger, DMA request and underrun interrupt off. The other channel keeps its bits.
void TestDeinitializationTurnsOwnChannelOffOnly() {
	ResetCase();
	DACAdapterF4 dac(&regs, 1);

	dac.SetParameters(DACAdapterF4::Parameters{});
	regs.CR |= channel1Bits | channel2Bits;
	EXPECT((regs.CR & DAC_CR_EN1) != 0);

	EXPECT(dac.Deinitialization() == ResultStatus::ok);
	EXPECT(regs.CR == channel2Bits);
	EXPECT(LL_DAC_IsEnabled(&regs, LL_DAC_CHANNEL_1) == 0);
	EXPECT(LL_DAC_IsEnabled(&regs, LL_DAC_CHANNEL_2) != 0);
}


// The same call on channel 2 leaves channel 1 as it was.
void TestChannel2DeinitializationLeavesChannel1() {
	ResetCase();
	DACAdapterF4 dac(&regs, 2);

	dac.SetParameters(DACAdapterF4::Parameters{});
	regs.CR |= channel1Bits | channel2Bits;

	EXPECT(dac.Deinitialization() == ResultStatus::ok);
	EXPECT(regs.CR == channel1Bits);
}


// The before-hook runs first, the channel is turned off, and the after-hook runs last and sees the channel off.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	DACAdapterF4 dac(&regs, 1);
	std::vector<int> order;
	bool channelOffAtAfter = false;

	dac.SetParameters(DACAdapterF4::Parameters{});
	dac.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	dac.afterPeripheryDeinitialization = [&order, &channelOffAtAfter]() -> ResultStatus {
		order.push_back(3);
		channelOffAtAfter = (regs.CR & DAC_CR_EN1) == 0;
		return ResultStatus::ok;
	};

	EXPECT(dac.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(channelOffAtAfter);
}


// A failing before-hook changes nothing: the channel stays on, the state stays initialized, and the after-hook does not run.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	DACAdapterF4 dac(&regs, 1);
	int afterCalls = 0;

	dac.SetParameters(DACAdapterF4::Parameters{});
	regs.CR |= channel1Bits;
	dac.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::error; };
	dac.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(dac.Deinitialization() == ResultStatus::error);
	EXPECT(regs.CR == channel1Bits);
	EXPECT(afterCalls == 0);
	EXPECT(dac.Write(0x123) == ResultStatus::ok);
}


// A failing after-hook does not undo the turn-off: the state is deinitialized, so the operations are refused.
void TestFailingAfterHookKeepsTheTurnOff() {
	ResetCase();
	DACAdapterF4 dac(&regs, 1);

	dac.SetParameters(DACAdapterF4::Parameters{});
	dac.afterPeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::error; };

	EXPECT(dac.Deinitialization() == ResultStatus::error);
	EXPECT((regs.CR & DAC_CR_EN1) == 0);
	ExpectAllOperationsRefused(dac);
}


// After Deinitialization() every operation that returns a status is refused, and the IRQ handler is not gated.
void TestOperationsRefusedAfterDeinitialization() {
	ResetCase();
	DACAdapterF4 dac(&regs, 1);

	dac.SetParameters(DACAdapterF4::Parameters{});
	EXPECT(dac.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(dac);
}


// A SetParameters() after the deinitialization brings the channel back, and the operations work again.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetCase();
	DACAdapterF4 dac(&regs, 1);

	dac.SetParameters(DACAdapterF4::Parameters{});
	EXPECT(dac.Deinitialization() == ResultStatus::ok);

	dac.SetParameters(DACAdapterF4::Parameters{});
	EXPECT(dac.Write(0x123) == ResultStatus::ok);
	EXPECT(dac.Enable() == ResultStatus::ok);
	EXPECT(dac.Disable() == ResultStatus::ok);
	EXPECT((regs.CR & DAC_CR_EN1) == 0);
}


// A never-initialized adapter has nothing to turn off, so its destructor leaves the channel bits alone.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	regs.CR = DAC_CR_EN1;
	{
		DACAdapterF4 dac(&regs, 1);
	}
	EXPECT(regs.CR == DAC_CR_EN1);
}


// An initialized adapter turns its channel off when it goes out of scope.
void TestInitializedDestructorTurnsChannelOff() {
	ResetCase();
	regs.CR = channel2Bits;
	{
		DACAdapterF4 dac(&regs, 1);
		dac.SetParameters(DACAdapterF4::Parameters{});
	}
	EXPECT((regs.CR & DAC_CR_EN1) == 0);
	EXPECT(regs.CR == channel2Bits);
}


}


int main() {
	TestDeinitializationTurnsOwnChannelOffOnly();
	TestChannel2DeinitializationLeavesChannel1();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestFailingAfterHookKeepsTheTurnOff();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestNeverInitializedDestructorDoesNothing();
	TestInitializedDestructorTurnsChannelOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDacDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDacDeinitializationF4: all checks passed\n");
	return 0;
}
