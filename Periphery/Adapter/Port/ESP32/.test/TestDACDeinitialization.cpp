#include <VHAL.h>
#include <driver/dac_oneshot.h>
#include <Adapter/Port/ESP32/Common/DACAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 DAC adapter, against the oneshot model in shim/driver/dac_oneshot.h. The adapter
// deletes its oneshot channel, and a failed delete returns error with the handle kept, so a second call finishes the work. After a
// successful call, Write(), Enable() and Disable() return noInit until the next successful SetParameters().

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestDACDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define DAC_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	dacStubRegistry.channelInUse[0] = false;
	dacStubRegistry.channelInUse[1] = false;
	dacStubRegistry.calls.clear();
	dacStubRegistry.failCall = nullptr;
	hookLog.clear();
}


void ClearCalls() {
	dacStubRegistry.calls.clear();
}


// Exposes the state the adapter keeps for its own checks.
class DACProbe : public DACAdapterESP {
public:
	DACProbe(dac_channel_t dacChannel) : DACAdapterESP(dacChannel) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


void SetUpChannel(DACProbe& dac) {
	dac.SetParameters(DACAdapterESP::Parameters{});
	DAC_TRUE(dac.State() == IAdapter::PeripheryState::initialized);
	DAC_TRUE(dacStubRegistry.channelInUse[DAC_CHAN_0]);
}


// The oneshot channel is deleted and the channel is free again. The state is deinitialized.
void TestDeinitializationDeletesChannel() {
	ResetDriver();
	DACProbe dac(DAC_CHAN_0);
	SetUpChannel(dac);
	ClearCalls();

	DAC_TRUE(dac.Deinitialization() == ResultStatus::ok);
	DAC_TRUE(!dacStubRegistry.channelInUse[DAC_CHAN_0]);
	DAC_TRUE(dacStubRegistry.calls.size() == 1 && dacStubRegistry.calls[0] == "dac_oneshot_del_channel");
	DAC_TRUE(dac.State() == IAdapter::PeripheryState::deinitialized);
}


// A failed delete returns error and keeps the channel and the state. A second call deletes the channel.
void TestFailedDeleteKeepsChannelAndState() {
	ResetDriver();
	DACProbe dac(DAC_CHAN_0);
	SetUpChannel(dac);
	bool afterRan = false;
	dac.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	dacStubRegistry.failCall = "dac_oneshot_del_channel";

	DAC_TRUE(dac.Deinitialization() == ResultStatus::error);
	DAC_TRUE(dacStubRegistry.channelInUse[DAC_CHAN_0]);
	DAC_TRUE(dac.State() == IAdapter::PeripheryState::initialized);
	DAC_TRUE(!afterRan);

	ClearCalls();
	DAC_TRUE(dac.Deinitialization() == ResultStatus::ok);
	DAC_TRUE(!dacStubRegistry.channelInUse[DAC_CHAN_0]);
	DAC_TRUE(dacStubRegistry.calls.size() == 1 && dacStubRegistry.calls[0] == "dac_oneshot_del_channel");
	DAC_TRUE(dac.State() == IAdapter::PeripheryState::deinitialized);
	DAC_TRUE(afterRan);
}


// After deinitialization, Write(), Enable() and Disable() return noInit, and the driver is not called.
void TestOperationsRefuseAfterDeinitialization() {
	ResetDriver();
	DACProbe dac(DAC_CHAN_0);
	SetUpChannel(dac);
	DAC_TRUE(dac.Deinitialization() == ResultStatus::ok);
	ClearCalls();

	DAC_TRUE(dac.Write(0x80) == ResultStatus::noInit);
	DAC_TRUE(dac.Enable() == ResultStatus::noInit);
	DAC_TRUE(dac.Disable() == ResultStatus::noInit);
	DAC_TRUE(dacStubRegistry.calls.empty());
	DAC_TRUE(!dacStubRegistry.channelInUse[DAC_CHAN_0]);
}


// SetParameters() after deinitialization creates the channel again, and Write() works.
void TestReinitializationAfterDeinitialization() {
	ResetDriver();
	DACProbe dac(DAC_CHAN_0);
	SetUpChannel(dac);
	DAC_TRUE(dac.Deinitialization() == ResultStatus::ok);

	SetUpChannel(dac);
	DAC_TRUE(dac.Write(0x80) == ResultStatus::ok);
}


// The before-hook sees the channel still in use. The after-hook sees it released and the state deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	DACProbe dac(DAC_CHAN_0);
	SetUpChannel(dac);

	dac.beforePeripheryDeinitialization = [&dac]() -> ResultStatus {
		hookLog.push_back(dacStubRegistry.channelInUse[DAC_CHAN_0] ? "before:held" : "before:released");
		DAC_TRUE(dac.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	dac.afterPeripheryDeinitialization = [&dac]() -> ResultStatus {
		hookLog.push_back(!dacStubRegistry.channelInUse[DAC_CHAN_0] ? "after:released" : "after:held");
		DAC_TRUE(dac.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	DAC_TRUE(dac.Deinitialization() == ResultStatus::ok);
	DAC_TRUE(hookLog.size() == 2);
	DAC_TRUE(hookLog.size() == 2 && hookLog[0] == "before:held");
	DAC_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the driver untouched and the state initialized. Once the hook passes, a second call
// deletes the channel, so the adapter's destructor has nothing left to leak.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	DACProbe dac(DAC_CHAN_0);
	SetUpChannel(dac);
	dac.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	ClearCalls();

	DAC_TRUE(dac.Deinitialization() == ResultStatus::error);
	DAC_TRUE(dacStubRegistry.calls.empty());
	DAC_TRUE(dacStubRegistry.channelInUse[DAC_CHAN_0]);
	DAC_TRUE(dac.State() == IAdapter::PeripheryState::initialized);

	dac.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::ok;
	};
	DAC_TRUE(dac.Deinitialization() == ResultStatus::ok);
	DAC_TRUE(!dacStubRegistry.channelInUse[DAC_CHAN_0]);
	DAC_TRUE(dac.State() == IAdapter::PeripheryState::deinitialized);
}


// A never-initialized adapter's destructor calls nothing. An initialized one releases its channel.
void TestDestructorReleasesOnlyAnInitializedAdapter() {
	ResetDriver();
	{
		DACProbe neverInitialized(DAC_CHAN_0);
		ClearCalls();
	}
	DAC_TRUE(dacStubRegistry.calls.empty());

	ResetDriver();
	{
		DACProbe initialized(DAC_CHAN_0);
		SetUpChannel(initialized);
	}
	DAC_TRUE(!dacStubRegistry.channelInUse[DAC_CHAN_0]);
}


}


int main() {
	TestDeinitializationDeletesChannel();
	TestFailedDeleteKeepsChannelAndState();
	TestOperationsRefuseAfterDeinitialization();
	TestReinitializationAfterDeinitialization();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestDestructorReleasesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestDACDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestDACDeinitialization: all checks passed\n");
	return 0;
}
