#include <VHAL.h>
#include <esp_ldo_regulator.h>
#include <Adapter/Port/ESP32/Common/LDOAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 LDO adapter, against the driver stub in shim/esp_ldo_regulator.h. The stub keeps
// the driver's reference count per channel. Deinitialization() must drop only this adapter's reference: a channel another user
// holds stays on, and the adapter's operations return noInit until the next successful SetParameters().


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestLDODeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define LDO_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	ldoStubRegistry = {};
}


void ClearCalls() {
	ldoStubRegistry.calls.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (ldoStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != ldoStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


// Sets the adapter up on a channel. The adjustable flag is the only one the tests need.
ResultStatus SetUpLdo(LDOAdapterESP& ldo, uint8 channelId, uint32 voltageMv, bool adjustable) {
	LDOAdapter::Parameters params;
	params.channelId = channelId;
	params.voltageMv = voltageMv;
	if (adjustable) {
		params.flags = LDOAdapterESP::Flag::Adjustable;
	}

	return ldo.SetParameters(params);
}


int RefCount(uint8 channelId) {
	return ldoStubRegistry.channelState[channelId].ref_cnt;
}


// The adapter's own reference is dropped, the channel switches off, and every operation then returns noInit.
void TestDeinitializationReleasesOwnReference() {
	ResetDriver();
	LDOAdapterESP ldo;
	LDO_TRUE(SetUpLdo(ldo, 1, 3300, false) == ResultStatus::ok);
	LDO_TRUE(RefCount(1) == 1);
	ClearCalls();

	LDO_TRUE(ldo.Deinitialization() == ResultStatus::ok);
	LDO_TRUE(CallsAre({ "esp_ldo_release_channel" }));
	LDO_TRUE(RefCount(1) == 0);
	LDO_TRUE(!ldoStubRegistry.enabled[1]);

	LDO_TRUE(ldo.Acquire() == ResultStatus::noInit);
	LDO_TRUE(ldo.Release() == ResultStatus::noInit);
	LDO_TRUE(ldo.SetVoltage(3000) == ResultStatus::noInit);
}


// Two users share a non-adjustable channel. Deinitializing one keeps the channel on for the other.
void TestSharedChannelStaysOnForOtherUser() {
	ResetDriver();
	LDOAdapterESP first;
	LDOAdapterESP second;
	LDO_TRUE(SetUpLdo(first, 1, 3300, false) == ResultStatus::ok);
	LDO_TRUE(SetUpLdo(second, 1, 3300, false) == ResultStatus::ok);
	LDO_TRUE(RefCount(1) == 2);

	LDO_TRUE(first.Deinitialization() == ResultStatus::ok);
	LDO_TRUE(RefCount(1) == 1);
	LDO_TRUE(ldoStubRegistry.enabled[1]);
	LDO_TRUE(second.Release() == ResultStatus::ok);
	LDO_TRUE(RefCount(1) == 0);
}


// SetParameters() after Deinitialization() acquires the channel again, and an adjustable channel can be changed.
void TestSetParametersAfterDeinitializationWorks() {
	ResetDriver();
	LDOAdapterESP ldo;
	LDO_TRUE(SetUpLdo(ldo, 2, 1800, true) == ResultStatus::ok);
	LDO_TRUE(ldo.Deinitialization() == ResultStatus::ok);

	LDO_TRUE(SetUpLdo(ldo, 2, 1800, true) == ResultStatus::ok);
	LDO_TRUE(RefCount(2) == 1);
	LDO_TRUE(ldo.SetVoltage(2500) == ResultStatus::ok);
	LDO_TRUE(ldoStubRegistry.channelState[2].voltage_mv == 2500);
}


// A failing before-hook returns its status and nothing changes: no driver call, the reference stays, the channel adjusts.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	LDOAdapterESP ldo;
	LDO_TRUE(SetUpLdo(ldo, 2, 1800, true) == ResultStatus::ok);
	ClearCalls();

	ldo.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::error; };
	LDO_TRUE(ldo.Deinitialization() == ResultStatus::error);
	LDO_TRUE(ldoStubRegistry.calls.empty());
	LDO_TRUE(RefCount(2) == 1);
	LDO_TRUE(ldo.SetVoltage(2000) == ResultStatus::ok);
}


// The hooks run in order: before, the release, then after.
void TestHooksRunInOrder() {
	ResetDriver();
	LDOAdapterESP ldo;
	LDO_TRUE(SetUpLdo(ldo, 1, 3300, false) == ResultStatus::ok);
	ClearCalls();

	ldo.beforePeripheryDeinitialization = [] () -> ResultStatus {
		ldoStubRegistry.calls.push_back("before");
		return ResultStatus::ok;
	};
	ldo.afterPeripheryDeinitialization = [] () -> ResultStatus {
		ldoStubRegistry.calls.push_back("after");
		return ResultStatus::ok;
	};

	LDO_TRUE(ldo.Deinitialization() == ResultStatus::ok);
	LDO_TRUE(CallsAre({ "before", "esp_ldo_release_channel", "after" }));
}


// A failing release returns error with the state unchanged: the reference and the adjust operation remain, the after-hook does
// not run, and a second call succeeds.
void TestFailingReleaseKeepsChannel() {
	ResetDriver();
	LDOAdapterESP ldo;
	LDO_TRUE(SetUpLdo(ldo, 2, 1800, true) == ResultStatus::ok);

	bool afterRan = false;
	ldo.afterPeripheryDeinitialization = [&afterRan] () -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};

	ldoStubRegistry.failCall = "esp_ldo_release_channel";
	LDO_TRUE(ldo.Deinitialization() == ResultStatus::error);
	LDO_TRUE(!afterRan);
	LDO_TRUE(RefCount(2) == 1);
	LDO_TRUE(ldo.SetVoltage(2200) == ResultStatus::ok);

	LDO_TRUE(ldo.Deinitialization() == ResultStatus::ok);
	LDO_TRUE(afterRan);
	LDO_TRUE(RefCount(2) == 0);
}


// A never-initialized adapter's destructor makes no driver call. An initialized one drops its reference. A deinitialized one
// makes no call on destruction.
void TestDestructorFollowsState() {
	ResetDriver();
	{
		LDOAdapterESP never;
		ClearCalls();
	}
	LDO_TRUE(ldoStubRegistry.calls.empty());

	ResetDriver();
	{
		LDOAdapterESP ldo;
		LDO_TRUE(SetUpLdo(ldo, 1, 3300, false) == ResultStatus::ok);
		ClearCalls();
	}
	LDO_TRUE(RefCount(1) == 0);
	LDO_TRUE(CallsAre({ "esp_ldo_release_channel" }));

	ResetDriver();
	{
		LDOAdapterESP ldo;
		LDO_TRUE(SetUpLdo(ldo, 1, 3300, false) == ResultStatus::ok);
		ldo.Deinitialization();
		ClearCalls();
	}
	LDO_TRUE(ldoStubRegistry.calls.empty());
}


// A SetParameters() that fails on an invalid channel leaves the state initialized (rule 3b): the adapter does not become usable
// again by accident, and Deinitialization() still succeeds with no reference left to drop.
void TestFailedSetParametersKeepsState() {
	ResetDriver();
	LDOAdapterESP ldo;
	LDO_TRUE(SetUpLdo(ldo, 1, 3300, false) == ResultStatus::ok);

	LDO_TRUE(SetUpLdo(ldo, 99, 3300, false) == ResultStatus::error);
	LDO_TRUE(RefCount(1) == 0);
	ClearCalls();

	LDO_TRUE(ldo.Deinitialization() == ResultStatus::ok);
	LDO_TRUE(ldoStubRegistry.calls.empty());
	LDO_TRUE(ldo.Acquire() == ResultStatus::noInit);
}


}


int main() {
	TestDeinitializationReleasesOwnReference();
	TestSharedChannelStaysOnForOtherUser();
	TestSetParametersAfterDeinitializationWorks();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestFailingReleaseKeepsChannel();
	TestDestructorFollowsState();
	TestFailedSetParametersKeepsState();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestLDODeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestLDODeinitialization: all checks passed\n");
	return 0;
}
