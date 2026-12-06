#include <VHAL.h>
#include <driver/gptimer.h>
#include <Adapter/Port/ESP32/Common/GPTimerAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 GPTimer adapter, against the driver stub in shim/driver/gptimer.h. The stub
// models the driver's state machine, so a call the driver would reject fails here too. The adapter must stop, disable and
// delete its own timer in that order, must refuse operations with noInit afterwards, and must come back on SetParameters().


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestGPTimerDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define GPTIMER_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	gptimerStubRegistry = {};
}


void ClearCalls() {
	gptimerStubRegistry.calls.clear();
	gptimerStubRegistry.callHandles.clear();
}


// True when the recorded calls, from the last ClearCalls(), are exactly the expected names in order.
bool CallsAre(const std::vector<std::string>& expected) {
	if (gptimerStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != gptimerStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


// True when every recorded driver call used the handle the adapter created first (the only live one).
bool AllCallsUseHandle(gptimer_handle_t handle) {
	for (gptimer_handle_t used : gptimerStubRegistry.callHandles) {
		if (used != handle) {
			return false;
		}
	}

	return true;
}


void SetUpTimer(GPTimerAdapterESP& timer) {
	GPTimerAdapter::Parameters params;
	timer.SetParameters(params);
}


// Stop, disable and delete run in that order on the adapter's own handle, and every operation then returns noInit.
void TestDeinitializationTurnsTimerOff() {
	ResetDriver();
	GPTimerAdapterESP timer;
	SetUpTimer(timer);
	timer.Start();
	ClearCalls();

	gptimer_handle_t handle = gptimerStubRegistry.lastHandle;
	GPTIMER_TRUE(timer.Deinitialization() == ResultStatus::ok);
	GPTIMER_TRUE(CallsAre({ "gptimer_stop", "gptimer_disable", "gptimer_del_timer" }));
	GPTIMER_TRUE(AllCallsUseHandle(handle));
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 0);

	GPTIMER_TRUE(timer.Start() == ResultStatus::noInit);
	GPTIMER_TRUE(timer.Stop() == ResultStatus::noInit);
	GPTIMER_TRUE(timer.SetAlarm(100, true) == ResultStatus::noInit);
	GPTIMER_TRUE(timer.SetCount(5) == ResultStatus::noInit);
}


// A timer that was never started is still disabled correctly: it is enabled, so stop is a no-op and disable runs.
void TestDeinitializationOfStoppedTimer() {
	ResetDriver();
	GPTimerAdapterESP timer;
	SetUpTimer(timer);
	ClearCalls();

	GPTIMER_TRUE(timer.Deinitialization() == ResultStatus::ok);
	GPTIMER_TRUE(CallsAre({ "gptimer_stop", "gptimer_disable", "gptimer_del_timer" }));
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 0);
}


// SetParameters() after Deinitialization() returns ok, creates a new timer and the operations work again.
void TestSetParametersAfterDeinitializationWorks() {
	ResetDriver();
	GPTimerAdapterESP timer;
	SetUpTimer(timer);
	timer.Deinitialization();

	GPTimerAdapter::Parameters params;
	GPTIMER_TRUE(timer.SetParameters(params) == ResultStatus::ok);
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 1);
	GPTIMER_TRUE(timer.Start() == ResultStatus::ok);
	GPTIMER_TRUE(timer.Stop() == ResultStatus::ok);
	GPTIMER_TRUE(timer.SetCount(7) == ResultStatus::ok);
}


// SetParameters() after Deinitialization() also re-arms a configured alarm: the adapter's own Initialization() sets the alarm,
// and that must not be refused as noInit while the state is still deinitialized.
void TestSetParametersWithAlarmAfterDeinitializationWorks() {
	ResetDriver();
	GPTimerAdapterESP timer;
	SetUpTimer(timer);
	timer.Deinitialization();

	GPTimerAdapter::Parameters params;
	params.alarmCount = 1000;
	GPTIMER_TRUE(timer.SetParameters(params) == ResultStatus::ok);
	GPTIMER_TRUE(timer.Start() == ResultStatus::ok);
}


// A failing before-hook returns its status, and nothing is changed: no driver call, the timer still runs. Once the hook passes,
// a second call deletes the timer, so the adapter's destructor has nothing left to leak.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	GPTimerAdapterESP timer;
	SetUpTimer(timer);
	timer.Start();
	ClearCalls();

	timer.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::error; };
	GPTIMER_TRUE(timer.Deinitialization() == ResultStatus::error);
	GPTIMER_TRUE(gptimerStubRegistry.calls.empty());
	GPTIMER_TRUE(timer.Stop() == ResultStatus::ok);

	timer.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::ok; };
	GPTIMER_TRUE(timer.Deinitialization() == ResultStatus::ok);
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 0);
}


// The hooks run in order: before, the timer's stop, disable and delete, then after.
void TestHooksRunInOrder() {
	ResetDriver();
	GPTimerAdapterESP timer;
	SetUpTimer(timer);
	ClearCalls();

	timer.beforePeripheryDeinitialization = [] () -> ResultStatus {
		gptimerStubRegistry.calls.push_back("before");
		return ResultStatus::ok;
	};
	timer.afterPeripheryDeinitialization = [] () -> ResultStatus {
		gptimerStubRegistry.calls.push_back("after");
		return ResultStatus::ok;
	};

	GPTIMER_TRUE(timer.Deinitialization() == ResultStatus::ok);
	GPTIMER_TRUE(CallsAre({ "before", "gptimer_stop", "gptimer_disable", "gptimer_del_timer", "after" }));
}


// A failing stop returns error with the state unchanged: the timer keeps its handle, the after-hook does not run, and a
// second call succeeds.
void TestFailingStopKeepsTimer() {
	ResetDriver();
	GPTimerAdapterESP timer;
	SetUpTimer(timer);
	timer.Start();
	ClearCalls();

	bool afterRan = false;
	timer.afterPeripheryDeinitialization = [&afterRan] () -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};

	gptimerStubRegistry.failCall = "gptimer_stop";
	GPTIMER_TRUE(timer.Deinitialization() == ResultStatus::error);
	GPTIMER_TRUE(!afterRan);
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 1);
	GPTIMER_TRUE(timer.Start() == ResultStatus::ok);

	GPTIMER_TRUE(timer.Deinitialization() == ResultStatus::ok);
	GPTIMER_TRUE(afterRan);
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 0);
}


// A never-initialized adapter's destructor makes no driver call. An initialized one's destructor deletes the timer, and an
// adapter that was already deinitialized makes no call on destruction.
void TestDestructorFollowsState() {
	ResetDriver();
	{
		GPTimerAdapterESP never;
		ClearCalls();
	}
	GPTIMER_TRUE(gptimerStubRegistry.calls.empty());

	ResetDriver();
	{
		GPTimerAdapterESP timer;
		SetUpTimer(timer);
		ClearCalls();
	}
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 0);
	GPTIMER_TRUE(CallsAre({ "gptimer_stop", "gptimer_disable", "gptimer_del_timer" }));

	ResetDriver();
	{
		GPTimerAdapterESP timer;
		SetUpTimer(timer);
		timer.Deinitialization();
		ClearCalls();
	}
	GPTIMER_TRUE(gptimerStubRegistry.calls.empty());
}


// Deinitializing one timer leaves a second, initialized timer running: its handle is not touched.
void TestNeighbourTimerIsUntouched() {
	ResetDriver();
	GPTimerAdapterESP first;
	GPTimerAdapterESP second;
	SetUpTimer(first);
	SetUpTimer(second);
	second.Start();
	gptimer_handle_t secondHandle = gptimerStubRegistry.lastHandle;
	ClearCalls();

	GPTIMER_TRUE(first.Deinitialization() == ResultStatus::ok);
	GPTIMER_TRUE(gptimerStubRegistry.handleCount == 1);
	for (gptimer_handle_t used : gptimerStubRegistry.callHandles) {
		GPTIMER_TRUE(used != secondHandle);
	}

	GPTIMER_TRUE(second.Stop() == ResultStatus::ok);
	GPTIMER_TRUE(second.Start() == ResultStatus::ok);
}


}


int main() {
	TestDeinitializationTurnsTimerOff();
	TestDeinitializationOfStoppedTimer();
	TestSetParametersAfterDeinitializationWorks();
	TestSetParametersWithAlarmAfterDeinitializationWorks();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestFailingStopKeepsTimer();
	TestDestructorFollowsState();
	TestNeighbourTimerIsUntouched();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestGPTimerDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestGPTimerDeinitialization: all checks passed\n");
	return 0;
}
