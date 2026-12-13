#include <VHAL.h>
#include <Stm32G0DmaSim.h>
#include <Stm32G0DacSim.h>
#include <Adapter/Port/STM32/G0/DacAdapterG0.h>
#include <cstdio>


// Host tests of the G0 DAC adapter's Deinitialization(). The register model of DAC1 is in shim/Stm32G0DacSim.h. The checks are:
// the channel is turned off with its trigger, DMA request and underrun interrupt, and the other channel keeps running; LL_DAC_DeInit
// is never called; a failing before-hook changes nothing; the hooks run around the channel-off; the operations return noInit until
// SetParameters(); and the destructor turns off only an initialized channel.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDacAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDacAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


const uint32 Channel1Mask = DAC_CR_EN1 | DAC_CR_TEN1 | DAC_CR_DMAEN1 | DAC_CR_DMAUDRIE1;
const uint32 Channel2Mask = DAC_CR_EN2 | DAC_CR_TEN2 | DAC_CR_DMAEN2 | DAC_CR_DMAUDRIE2;


void ResetCase() {
	simDac1 = DAC_TypeDef();
	simDacDeInitCalls.clear();
}


// A probe reads the state that the port keeps, and turns on the underrun interrupt of its channel, which the public API does not expose.
class DacProbeG0 : public DacAdapterG0 {
public:
	DacProbeG0(uint8 channel): DacAdapterG0(DAC1, channel) { }

	PeripheryState State() const {
		return peripheryState;
	}

	void EnableUnderrunInterrupt() {
		EnableIT_DmaUnderrun();
	}
};


// A running channel: the default parameters. SetParameters() enables the channel.
void StartChannel(DacProbeG0 &dac) {
	DacAdapterG0::Parameters parameters;
	dac.SetParameters(parameters);
}


// Deinitialization() turns off the channel with its trigger, DMA request and underrun interrupt, and leaves the other channel running.
void TestDeinitializationTurnsOnlyItsChannelOff() {
	ResetCase();
	DacProbeG0 channel1(1);
	DacProbeG0 channel2(2);
	StartChannel(channel1);
	StartChannel(channel2);
	channel1.EnableDmaRequest();
	channel1.EnableTrigger();
	channel1.EnableUnderrunInterrupt();
	uint32 channel2Before = simDac1.CR & Channel2Mask;
	EXPECT((simDac1.CR & Channel1Mask) == Channel1Mask);
	EXPECT(channel2Before & DAC_CR_EN2);

	EXPECT(channel1.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDac1.CR & Channel1Mask, 0);
	EXPECT_EQ(simDac1.CR & Channel2Mask, channel2Before);
	EXPECT(simDacDeInitCalls.empty());
	EXPECT(channel1.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(channel2.State() == IAdapter::PeripheryState::initialized);
}


// A failing before-hook stops the call: the channel keeps running, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	DacProbeG0 channel(1);
	StartChannel(channel);
	uint32 crBefore = simDac1.CR;
	channel.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(channel.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simDac1.CR, crBefore);
	EXPECT(simDacDeInitCalls.empty());
	EXPECT(channel.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the channel still enabled, and the after-hook sees it off and the state deinitialized.
void TestHooksRunAroundTheChannelOff() {
	ResetCase();
	DacProbeG0 channel(1);
	StartChannel(channel);
	bool enabledSeenByBeforeHook = false;
	// The after hook writes two flags into one struct, and its lambda captures that struct and the channel: two pointers, which a Callback::Function holds.
	struct AfterHookFlags {
		bool enabled = true;
		bool deinitialized = false;
	};
	AfterHookFlags afterFlags;
	bool& enabledSeenByAfterHook = afterFlags.enabled;
	bool& deinitializedSeenByAfterHook = afterFlags.deinitialized;
	channel.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		enabledSeenByBeforeHook = (simDac1.CR & DAC_CR_EN1) != 0;
		return ResultStatus::ok;
	};
	channel.afterPeripheryDeinitialization = [&afterFlags, &channel]() -> ResultStatus {
		afterFlags.enabled = (simDac1.CR & DAC_CR_EN1) != 0;
		afterFlags.deinitialized = channel.State() == IAdapter::PeripheryState::deinitialized;
		return ResultStatus::ok;
	};

	EXPECT(channel.Deinitialization() == ResultStatus::ok);
	EXPECT(enabledSeenByBeforeHook);
	EXPECT(!enabledSeenByAfterHook);
	EXPECT(deinitializedSeenByAfterHook);
}


// After the call, the operations that return a status return noInit and write no register. SetParameters() makes them work again.
void TestOperationsReturnNoInitUntilSetParameters() {
	ResetCase();
	DacProbeG0 channel(1);
	StartChannel(channel);
	EXPECT(channel.Deinitialization() == ResultStatus::ok);
	uint32 crAfterDeinit = simDac1.CR;

	uint16 buffer[1] = { 0x0800 };
	EXPECT(channel.Write(0x0800) == ResultStatus::noInit);
	EXPECT(channel.Enable() == ResultStatus::noInit);
	EXPECT(channel.Disable() == ResultStatus::noInit);
	EXPECT(channel.WriteContinuous(buffer, 1) == ResultStatus::noInit);
	EXPECT(channel.StopDma() == ResultStatus::noInit);
	EXPECT_EQ(simDac1.CR, crAfterDeinit);
	EXPECT_EQ(simDac1.DHR12R1, 0);

	StartChannel(channel);
	EXPECT(channel.Write(0x0800) == ResultStatus::ok);
	EXPECT_EQ(simDac1.DHR12R1, 0x0800);
	EXPECT(simDac1.CR & DAC_CR_EN1);
	EXPECT(channel.Disable() == ResultStatus::ok);
	EXPECT(!(simDac1.CR & DAC_CR_EN1));
}


// The destructor turns off only a channel that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedChannel() {
	ResetCase();
	{
		DacAdapterG0 neverInitialized(DAC1, 1);
	}
	EXPECT(simDacDeInitCalls.empty());
	EXPECT_EQ(simDac1.CR, 0);

	{
		DacAdapterG0 initialized(DAC1, 1);
		DacAdapterG0::Parameters parameters;
		initialized.SetParameters(parameters);
		EXPECT(simDac1.CR & DAC_CR_EN1);
	}
	EXPECT_EQ(simDac1.CR & Channel1Mask, 0);

	ResetCase();
	int afterHookCalls = 0;
	{
		DacAdapterG0 deinitialized(DAC1, 1);
		DacAdapterG0::Parameters parameters;
		deinitialized.SetParameters(parameters);
		deinitialized.afterPeripheryDeinitialization = [&]() -> ResultStatus {
			afterHookCalls++;
			return ResultStatus::ok;
		};
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
	}
	EXPECT_EQ(afterHookCalls, 1);
}


} // namespace


int main() {
	TestDeinitializationTurnsOnlyItsChannelOff();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunAroundTheChannelOff();
	TestOperationsReturnNoInitUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedChannel();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 DAC checks passed\n");
	return 0;
}
