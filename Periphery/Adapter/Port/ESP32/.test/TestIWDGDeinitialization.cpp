#include <VHAL.h>
#include <esp_task_wdt.h>
#include <Adapter/Port/ESP32/Common/IWDGAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 IWDG adapter, against the task watchdog stand-in in shim/esp_task_wdt.h. Start()
// subscribes the running task to the task watchdog. Deinitialization() releases that subscription and leaves the watchdog
// running, because the watchdog is shared. With no subscription the adapter has nothing to undo, so it returns notSupported.

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;
int taskIds[2] = {};


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestIWDGDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define IWDG_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// A task handle that stays valid for the whole test run. Two ids give two distinct tasks.
TaskHandle_t TaskOf(int id) {
	return &taskIds[id];
}


void ResetDriver() {
	taskWdtStubRegistry = {};
	hookLog.clear();
	freertosCurrentTask = TaskOf(0);
}


void ClearCalls() {
	taskWdtStubRegistry.calls.clear();
	taskWdtStubRegistry.callHandles.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (taskWdtStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != taskWdtStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


// Exposes the state the adapter keeps for its own checks.
class IWDGProbe : public IWDGAdapterESP {
public:
	IWDGAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// Brings the adapter up with the default deadline, and subscribes the running task through Start().
void SetUpStarted(IWDGProbe& iwdg) {
	iwdg.SetParameters(IWDGAdapter<void>::Parameters());
	iwdg.Start();
}


// Subscribes task 0, then releases it. The watchdog stays running and the subscription is gone.
void TestDeinitializationReleasesTheSubscribedTask() {
	ResetDriver();
	IWDGProbe iwdg;
	SetUpStarted(iwdg);
	IWDG_TRUE(taskWdtStubRegistry.subscribed.size() == 1);
	ClearCalls();

	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::ok);
	IWDG_TRUE(taskWdtStubRegistry.subscribed.empty());
	IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::deinitialized);
	IWDG_TRUE(taskWdtStubRegistry.running);
	IWDG_TRUE(CallsAre({ "delete" }));
}


// The release names the subscribed task, not the task that calls Deinitialization().
void TestReleasesTheSubscribedTaskNotTheCaller() {
	ResetDriver();
	IWDGProbe iwdg;
	SetUpStarted(iwdg);
	freertosCurrentTask = TaskOf(1);
	ClearCalls();

	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::ok);
	IWDG_TRUE(taskWdtStubRegistry.callHandles.size() == 1);
	IWDG_TRUE(taskWdtStubRegistry.callHandles[0] == TaskOf(0));
	IWDG_TRUE(taskWdtStubRegistry.subscribed.empty());
}


// The before-hook runs first, with the subscription still held. The after-hook runs last, with the state already deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	IWDGProbe iwdg;
	SetUpStarted(iwdg);

	iwdg.beforePeripheryDeinitialization = [&iwdg]() -> ResultStatus {
		hookLog.push_back(taskWdtStubRegistry.subscribed.size() == 1 ? "before:held" : "before:released");
		IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	iwdg.afterPeripheryDeinitialization = [&iwdg]() -> ResultStatus {
		hookLog.push_back(taskWdtStubRegistry.subscribed.empty() ? "after:released" : "after:held");
		IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::ok);
	IWDG_TRUE(hookLog.size() == 2);
	IWDG_TRUE(hookLog.size() == 2 && hookLog[0] == "before:held");
	IWDG_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the subscription and the state unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	IWDGProbe iwdg;
	SetUpStarted(iwdg);
	iwdg.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	ClearCalls();

	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::error);
	IWDG_TRUE(taskWdtStubRegistry.subscribed.size() == 1);
	IWDG_TRUE(taskWdtStubRegistry.calls.empty());
	IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::initialized);
}


// Without a Start() the adapter has no subscription to undo: notSupported, no hook, and no state change.
void TestNotStartedReturnsNotSupported() {
	ResetDriver();
	IWDGProbe iwdg;
	iwdg.SetParameters(IWDGAdapter<void>::Parameters());
	iwdg.beforePeripheryDeinitialization = []() -> ResultStatus {
		hookLog.push_back("before");
		return ResultStatus::ok;
	};
	ClearCalls();

	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::notSupported);
	IWDG_TRUE(hookLog.empty());
	IWDG_TRUE(taskWdtStubRegistry.calls.empty());
	IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::initialized);
}


// A failed release returns error with the subscription and the state kept, so a second call finishes the job.
void TestFailedReleaseKeepsTheSubscription() {
	ResetDriver();
	IWDGProbe iwdg;
	SetUpStarted(iwdg);
	bool afterRan = false;
	iwdg.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	taskWdtStubRegistry.failCall = "delete";

	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::error);
	IWDG_TRUE(taskWdtStubRegistry.subscribed.size() == 1);
	IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::initialized);
	IWDG_TRUE(!afterRan);

	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::ok);
	IWDG_TRUE(taskWdtStubRegistry.subscribed.empty());
	IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::deinitialized);
	IWDG_TRUE(afterRan);
}


// SetParameters() after a release brings the adapter back, and a new Start() subscribes again.
void TestSetParametersAfterDeinitializationWorks() {
	ResetDriver();
	IWDGProbe iwdg;
	SetUpStarted(iwdg);
	IWDG_TRUE(iwdg.Deinitialization() == ResultStatus::ok);
	ClearCalls();

	IWDG_TRUE(iwdg.SetParameters(IWDGAdapter<void>::Parameters()) == ResultStatus::ok);
	IWDG_TRUE(iwdg.State() == IWDGAdapter<void>::PeripheryState::initialized);
	IWDG_TRUE(taskWdtStubRegistry.running);
	IWDG_TRUE(CallsAre({ "reconfigure" }));

	iwdg.Start();
	IWDG_TRUE(taskWdtStubRegistry.subscribed.size() == 1);
}


// Reset() on a task that is not subscribed does not reach esp_task_wdt_reset(), whose error would abort through ESP_ERROR_CHECK:
// before Start(), and after Deinitialization().
void TestResetWithoutSubscriptionDoesNotFeed() {
	ResetDriver();
	IWDGProbe notStarted;
	notStarted.SetParameters(IWDGAdapter<void>::Parameters());
	ClearCalls();
	notStarted.Reset();
	IWDG_TRUE(taskWdtStubRegistry.calls.empty());

	ResetDriver();
	IWDGProbe released;
	SetUpStarted(released);
	IWDG_TRUE(released.Deinitialization() == ResultStatus::ok);
	ClearCalls();
	released.Reset();
	IWDG_TRUE(taskWdtStubRegistry.calls.empty());
}


// The destructor releases a started adapter, and does nothing for one that was never initialized.
void TestDestructorReleasesOnlyAnInitializedAdapter() {
	ResetDriver();
	{
		IWDGProbe started;
		SetUpStarted(started);
	}
	IWDG_TRUE(taskWdtStubRegistry.subscribed.empty());

	ResetDriver();
	{
		IWDGProbe neverInitialized;
		ClearCalls();
	}
	IWDG_TRUE(taskWdtStubRegistry.calls.empty());
}


}


int main() {
	TestDeinitializationReleasesTheSubscribedTask();
	TestReleasesTheSubscribedTaskNotTheCaller();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestNotStartedReturnsNotSupported();
	TestFailedReleaseKeepsTheSubscription();
	TestSetParametersAfterDeinitializationWorks();
	TestResetWithoutSubscriptionDoesNotFeed();
	TestDestructorReleasesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIWDGDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestIWDGDeinitialization: all checks passed\n");
	return 0;
}
