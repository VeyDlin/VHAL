#include <VHAL.h>
#include <driver/mcpwm_prelude.h>
#include <Adapter/Port/ESP32/Common/MCPWMAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 MCPWM adapter, against the driver stub in shim/driver/mcpwm_prelude.h. The stub
// keeps the driver's order rules and the live object counts. Deinitialization() must stop a started timer, disable it, delete
// the generators and comparators before the operator, and delete the timer last. A timer that was never started is not disabled.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestMCPWMDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define MCPWM_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	mcpwmStubRegistry = {};
}


void ClearCalls() {
	mcpwmStubRegistry.calls.clear();
	mcpwmStubRegistry.callHandles.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (mcpwmStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != mcpwmStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


bool AllReleased() {
	return mcpwmStubRegistry.liveTimers == 0 && mcpwmStubRegistry.liveOperators == 0
		&& mcpwmStubRegistry.liveComparators == 0 && mcpwmStubRegistry.liveGenerators == 0;
}


// One comparator and two generators on it, on timer 0 in up-counting mode.
void SetUpAdapter(MCPWMAdapterESP& mcpwm) {
	MCPWMAdapter::Parameters params;
	params.countMode = MCPWMAdapterESP::CountMode::Up;
	mcpwm.SetParameters(params);
	mcpwm.AddComparator(0);

	MCPWMAdapter::GeneratorConfig gen4;
	gen4.pin = 4;
	mcpwm.AddGenerator(gen4, 0);

	MCPWMAdapter::GeneratorConfig gen5;
	gen5.pin = 5;
	mcpwm.AddGenerator(gen5, 0);
}


// Stops the started timer, disables it, deletes both generators and the comparator, the operator, and the timer, in that order.
void TestDeinitializationStopsAndReleasesInOrder() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;
	SetUpAdapter(mcpwm);
	mcpwm.Start();
	ClearCalls();

	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::ok);
	MCPWM_TRUE(CallsAre({
		"mcpwm_timer_start_stop", "mcpwm_timer_disable",
		"mcpwm_del_generator", "mcpwm_del_generator",
		"mcpwm_del_comparator", "mcpwm_del_operator", "mcpwm_del_timer"
	}));
	MCPWM_TRUE(AllReleased());

	MCPWM_TRUE(mcpwm.AddComparator(0) == ResultStatus::noInit);
	MCPWM_TRUE(mcpwm.AddGenerator(MCPWMAdapter::GeneratorConfig(), 0) == ResultStatus::noInit);
	MCPWM_TRUE(mcpwm.SetCompare(0, 5) == ResultStatus::noInit);
	MCPWM_TRUE(mcpwm.SetDeadTime(0, 1, MCPWMAdapter::DeadTimeConfig()) == ResultStatus::noInit);
	MCPWM_TRUE(mcpwm.Start() == ResultStatus::noInit);
	MCPWM_TRUE(mcpwm.Stop() == ResultStatus::noInit);
}


// A timer that was never started was never enabled, so Deinitialization() deletes it without a disable call.
void TestNeverStartedTimerIsNotDisabled() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;
	SetUpAdapter(mcpwm);
	ClearCalls();

	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::ok);
	MCPWM_TRUE(CallsAre({
		"mcpwm_del_generator", "mcpwm_del_generator",
		"mcpwm_del_comparator", "mcpwm_del_operator", "mcpwm_del_timer"
	}));
	MCPWM_TRUE(AllReleased());
}


// SetParameters() after Deinitialization() builds the timer and operator again, and the operations work.
void TestSetParametersAfterDeinitializationWorks() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;
	SetUpAdapter(mcpwm);
	mcpwm.Deinitialization();

	MCPWMAdapter::Parameters params;
	params.countMode = MCPWMAdapterESP::CountMode::Up;
	MCPWM_TRUE(mcpwm.SetParameters(params) == ResultStatus::ok);
	MCPWM_TRUE(mcpwmStubRegistry.liveTimers == 1);
	MCPWM_TRUE(mcpwm.AddComparator(0) == ResultStatus::ok);
	MCPWM_TRUE(mcpwm.Start() == ResultStatus::ok);
}


// A failing before-hook returns its status and nothing is changed: no driver call, the timer still runs. Once the hook passes,
// a second call releases every handle, so the adapter's destructor has nothing left to leak.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;
	SetUpAdapter(mcpwm);
	mcpwm.Start();
	ClearCalls();

	mcpwm.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::error; };
	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::error);
	MCPWM_TRUE(mcpwmStubRegistry.calls.empty());
	MCPWM_TRUE(mcpwm.Stop() == ResultStatus::ok);

	mcpwm.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::ok; };
	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::ok);
	MCPWM_TRUE(AllReleased());
}


// The hooks run in order: before, the driver calls, then after.
void TestHooksRunInOrder() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;
	SetUpAdapter(mcpwm);
	mcpwm.Start();
	ClearCalls();

	mcpwm.beforePeripheryDeinitialization = [] () -> ResultStatus {
		mcpwmStubRegistry.calls.push_back("before");
		return ResultStatus::ok;
	};
	mcpwm.afterPeripheryDeinitialization = [] () -> ResultStatus {
		mcpwmStubRegistry.calls.push_back("after");
		return ResultStatus::ok;
	};

	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::ok);
	MCPWM_TRUE(CallsAre({
		"before",
		"mcpwm_timer_start_stop", "mcpwm_timer_disable",
		"mcpwm_del_generator", "mcpwm_del_generator",
		"mcpwm_del_comparator", "mcpwm_del_operator", "mcpwm_del_timer",
		"after"
	}));
}


// A failing disable returns error with the resources kept and the after-hook not run. The comparator still takes a compare value,
// and a second call releases everything.
void TestFailingDisableKeepsResources() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;
	SetUpAdapter(mcpwm);
	mcpwm.Start();

	bool afterRan = false;
	mcpwm.afterPeripheryDeinitialization = [&afterRan] () -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};

	mcpwmStubRegistry.failCall = "mcpwm_timer_disable";
	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::error);
	MCPWM_TRUE(!afterRan);
	MCPWM_TRUE(mcpwmStubRegistry.liveTimers == 1);
	MCPWM_TRUE(mcpwmStubRegistry.liveComparators == 1);
	MCPWM_TRUE(mcpwm.SetCompare(0, 5) == ResultStatus::ok);

	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::ok);
	MCPWM_TRUE(afterRan);
	MCPWM_TRUE(AllReleased());
}


// A failing generator delete returns error before anything is deleted, and a second call deletes them all.
void TestFailingGeneratorDeleteKeepsResources() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;
	SetUpAdapter(mcpwm);

	mcpwmStubRegistry.failCall = "mcpwm_del_generator";
	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::error);
	MCPWM_TRUE(mcpwmStubRegistry.liveGenerators == 2);

	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::ok);
	MCPWM_TRUE(AllReleased());
}


// A SetParameters() whose connect step fails releases the timer and operator it had created, so the adapter holds nothing and
// a later Deinitialization() makes no driver call.
void TestFailedSetParametersReleasesPartialResources() {
	ResetDriver();
	MCPWMAdapterESP mcpwm;

	MCPWMAdapter::Parameters params;
	params.countMode = MCPWMAdapterESP::CountMode::Up;
	mcpwmStubRegistry.failCall = "mcpwm_operator_connect_timer";
	MCPWM_TRUE(mcpwm.SetParameters(params) == ResultStatus::error);
	MCPWM_TRUE(AllReleased());

	ClearCalls();
	MCPWM_TRUE(mcpwm.Deinitialization() == ResultStatus::ok);
	MCPWM_TRUE(mcpwmStubRegistry.calls.empty());
}


// A never-initialized adapter's destructor makes no driver call. An initialized one releases everything. A deinitialized one
// makes no call on destruction.
void TestDestructorFollowsState() {
	ResetDriver();
	{
		MCPWMAdapterESP never;
		ClearCalls();
	}
	MCPWM_TRUE(mcpwmStubRegistry.calls.empty());

	ResetDriver();
	{
		MCPWMAdapterESP mcpwm;
		SetUpAdapter(mcpwm);
		ClearCalls();
	}
	MCPWM_TRUE(AllReleased());
	MCPWM_TRUE(CallsAre({
		"mcpwm_del_generator", "mcpwm_del_generator",
		"mcpwm_del_comparator", "mcpwm_del_operator", "mcpwm_del_timer"
	}));

	ResetDriver();
	{
		MCPWMAdapterESP mcpwm;
		SetUpAdapter(mcpwm);
		mcpwm.Deinitialization();
		ClearCalls();
	}
	MCPWM_TRUE(mcpwmStubRegistry.calls.empty());
}


// Deinitializing one adapter never touches the timer of a second adapter.
void TestNeighbourTimerIsUntouched() {
	ResetDriver();
	MCPWMAdapterESP first;
	MCPWMAdapterESP second;
	SetUpAdapter(first);

	MCPWMAdapter::Parameters params;
	params.countMode = MCPWMAdapterESP::CountMode::Up;
	second.SetParameters(params);
	const void *secondTimer = mcpwmStubRegistry.lastTimer;
	ClearCalls();

	MCPWM_TRUE(first.Deinitialization() == ResultStatus::ok);
	for (const void *used : mcpwmStubRegistry.callHandles) {
		MCPWM_TRUE(used != secondTimer);
	}
	MCPWM_TRUE(mcpwmStubRegistry.liveTimers == 1);
}


}


int main() {
	TestDeinitializationStopsAndReleasesInOrder();
	TestNeverStartedTimerIsNotDisabled();
	TestSetParametersAfterDeinitializationWorks();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestFailingDisableKeepsResources();
	TestFailingGeneratorDeleteKeepsResources();
	TestFailedSetParametersReleasesPartialResources();
	TestDestructorFollowsState();
	TestNeighbourTimerIsUntouched();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestMCPWMDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestMCPWMDeinitialization: all checks passed\n");
	return 0;
}
