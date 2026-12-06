#include <VHAL.h>
#include <Stm32G4DmaSim.h>
#include <Stm32G4DacSim.h>
#include <Adapter/Port/STM32/G4/DACAdapterG4.h>
#include <cstdio>
#include <cstring>


// Host tests of the G4 DAC adapter's Deinitialization(): the channel is turned off with its own trigger, DMA request and
// underrun interrupt, the other channel keeps its bits, LL_DAC_DeInit() is never called because it would reset both channels,
// the hooks run in order, the operations that return a status refuse with noInit until SetParameters(), SetParameters() works
// again, and the destructor turns an initialized channel off.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDacAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestDacAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


constexpr uint8 firstChannel = 1;
constexpr uint8 secondChannel = 2;


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class DacStateProbe: public DACAdapterG4 {
public:
	DacStateProbe(DAC_TypeDef *dac, uint8 channel): DACAdapterG4(dac, channel) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


DACAdapterG4::Parameters ConfiguredParameters() {
	DACAdapterG4::Parameters value;
	return value;
}


// The channel bits of the second channel, which a deinitialization of the first must leave alone.
constexpr uint32 secondChannelBits = DAC_CR_EN2 | DAC_CR_TEN2 | DAC_CR_DMAEN2 | DAC_CR_DMAUDRIE2;
constexpr uint32 firstChannelBits = DAC_CR_EN1 | DAC_CR_TEN1 | DAC_CR_DMAEN1 | DAC_CR_DMAUDRIE1;


void ResetSimulation() {
	simDacDeInitCalls.clear();
}


// Both channels run with a trigger, a DMA request and the underrun interrupt on.
void StartBothChannels(DAC_TypeDef &registers, DacStateProbe &first, DacStateProbe &second) {
	EXPECT(first.State() == IAdapter::PeripheryState::notInitialized);
	first.SetParameters(ConfiguredParameters());
	second.SetParameters(ConfiguredParameters());
	registers.CR |= firstChannelBits | secondChannelBits;
}


// The channel is turned off with its own bits only. The other channel keeps its bits, and LL_DAC_DeInit() is not called.
void TestDeinitializationTurnsOffOwnChannelOnly() {
	ResetSimulation();
	DAC_TypeDef registers;
	DacStateProbe first(&registers, firstChannel);
	DacStateProbe second(&registers, secondChannel);
	StartBothChannels(registers, first, second);

	EXPECT(first.Deinitialization() == ResultStatus::ok);
	EXPECT((registers.CR & firstChannelBits) == 0);
	EXPECT((registers.CR & secondChannelBits) == secondChannelBits);
	EXPECT_EQ(simDacDeInitCalls.size(), 0);
	EXPECT(first.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(second.State() == IAdapter::PeripheryState::initialized);
}


// A failing before-hook changes nothing and the call returns its status. The after-hook runs after the channel is off.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetSimulation();
	DAC_TypeDef registers;
	DacStateProbe first(&registers, firstChannel);
	DacStateProbe second(&registers, secondChannel);
	StartBothChannels(registers, first, second);

	bool enabledInBefore = false;
	bool disabledInAfter = false;
	first.beforePeripheryDeinitialization = [&registers, &enabledInBefore] () -> ResultStatus {
		enabledInBefore = (registers.CR & DAC_CR_EN1) != 0;
		return ResultStatus::ok;
	};
	first.afterPeripheryDeinitialization = [&registers, &disabledInAfter] () -> ResultStatus {
		disabledInAfter = (registers.CR & DAC_CR_EN1) == 0;
		return ResultStatus::ok;
	};

	EXPECT(first.Deinitialization() == ResultStatus::ok);
	EXPECT(enabledInBefore);
	EXPECT(disabledInAfter);

	DAC_TypeDef otherRegisters;
	DacStateProbe other(&otherRegisters, firstChannel);
	other.SetParameters(ConfiguredParameters());
	otherRegisters.CR |= firstChannelBits;
	uint32 before = otherRegisters.CR;
	other.beforePeripheryDeinitialization = [] () -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(other.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(otherRegisters.CR, before);
	EXPECT(other.State() == IAdapter::PeripheryState::initialized);
}


// After Deinitialization() every operation that returns a status refuses with noInit, and none of them writes the registers.
void TestStatusOperationsRefuseWithNoInitAndWriteNothing() {
	ResetSimulation();
	DAC_TypeDef registers;
	DacStateProbe channel(&registers, firstChannel);
	channel.SetParameters(ConfiguredParameters());
	EXPECT(channel.Deinitialization() == ResultStatus::ok);
	DAC_TypeDef before = registers;

	EXPECT(channel.Write(0x123) == ResultStatus::noInit);
	EXPECT(channel.Enable() == ResultStatus::noInit);
	EXPECT(channel.Disable() == ResultStatus::noInit);
	uint16 samples[2] = { 1, 2 };
	EXPECT(channel.WriteContinuous(samples, 2) == ResultStatus::noInit);
	EXPECT(channel.StopDMA() == ResultStatus::noInit);
	EXPECT(std::memcmp(&registers, &before, sizeof(DAC_TypeDef)) == 0);
	EXPECT_EQ(registers.DHR12R1, 0);
}


// A following SetParameters() returns the channel to service: the state is initialized before the channel is enabled, so the
// enable runs, and Write() works again.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetSimulation();
	DAC_TypeDef registers;
	DacStateProbe channel(&registers, firstChannel);
	channel.SetParameters(ConfiguredParameters());
	EXPECT(channel.Deinitialization() == ResultStatus::ok);
	EXPECT((registers.CR & DAC_CR_EN1) == 0);

	channel.SetParameters(ConfiguredParameters());
	EXPECT(channel.State() == IAdapter::PeripheryState::initialized);
	EXPECT((registers.CR & DAC_CR_EN1) != 0);
	EXPECT(channel.Write(0x123) == ResultStatus::ok);
	EXPECT_EQ(registers.DHR12R1, 0x123);
}


// An initialized channel is turned off by its destructor, and a never-initialized one leaves the registers alone. A channel that
// was deinitialized before its destructor runs is not deinitialized again.
void TestDestructorTurnsOffInitializedChannelOnly() {
	ResetSimulation();
	DAC_TypeDef neverRegisters;
	DAC_TypeDef initializedRegisters;
	DAC_TypeDef deinitializedRegisters;

	DAC_TypeDef fresh;
	{
		DacStateProbe never(&neverRegisters, firstChannel);
	}
	EXPECT(std::memcmp(&neverRegisters, &fresh, sizeof(DAC_TypeDef)) == 0);

	{
		DacStateProbe initialized(&initializedRegisters, firstChannel);
		initialized.SetParameters(ConfiguredParameters());
		initializedRegisters.CR |= firstChannelBits;
	}
	EXPECT((initializedRegisters.CR & DAC_CR_EN1) == 0);
	EXPECT((initializedRegisters.CR & firstChannelBits) == 0);

	{
		DacStateProbe deinitialized(&deinitializedRegisters, firstChannel);
		deinitialized.SetParameters(ConfiguredParameters());
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		deinitializedRegisters.CR |= DAC_CR_EN1;
	}
	EXPECT((deinitializedRegisters.CR & DAC_CR_EN1) != 0);
	EXPECT_EQ(simDacDeInitCalls.size(), 0);
}


}


int main() {
	TestDeinitializationTurnsOffOwnChannelOnly();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestStatusOperationsRefuseWithNoInitAndWriteNothing();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestDestructorTurnsOffInitializedChannelOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDacAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDacAdapterG4: all checks passed\n");
	return 0;
}
