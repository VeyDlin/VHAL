#include <VHAL.h>
#include <driver/ppa.h>
#include <Adapter/Port/ESP32/Common/PPAAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 PPA adapter, against the driver stand-in in shim/driver/ppa.h. PPA has no
// configuration and no initialized state. Deinitialization() unregisters the fill, blend and scale-rotate-mirror clients it holds,
// and the next operation registers its client again.

namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestPPADeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define PPA_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	ppaStubRegistry = {};
}


void ClearCalls() {
	ppaStubRegistry.calls.clear();
	ppaStubRegistry.callHandles.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (ppaStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != ppaStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


int LiveCount(ppa_operation_t operation) {
	int count = 0;
	for (const PpaClientRecord &record : ppaStubRegistry.liveClients) {
		if (record.operation == operation) {
			count++;
		}
	}

	return count;
}


// Registers a fill client, a blend client and a scale-rotate-mirror client, one operation each.
void RunEachOperation(PPAAdapterESP& ppa) {
	static uint8 buffer[64] = {};

	ppa.Fill(buffer, sizeof(buffer), 8, 8, PPAAdapter::Color(), PPAAdapterESP::FillColorFormat::RGB888);

	PPAAdapter::BlendConfig blend;
	blend.background.buffer = buffer;
	blend.bgFormat = PPAAdapterESP::BlendColorFormat::RGB888;
	blend.foreground.buffer = buffer;
	blend.fgFormat = PPAAdapterESP::BlendColorFormat::RGB888;
	blend.output.buffer = buffer;
	blend.outFormat = PPAAdapterESP::BlendColorFormat::RGB888;
	ppa.Blend(blend);

	PPAAdapter::SrmConfig srm;
	srm.input.buffer = buffer;
	srm.inFormat = PPAAdapterESP::SrmColorFormat::RGB888;
	srm.output.buffer = buffer;
	srm.outFormat = PPAAdapterESP::SrmColorFormat::RGB888;
	ppa.ScaleRotateMirror(srm);
}


// Unregisters all three clients, in the order fill, blend, scale-rotate-mirror, and none is held afterwards.
void TestDeinitializationUnregistersAllClients() {
	ResetDriver();
	PPAAdapterESP ppa;
	RunEachOperation(ppa);
	PPA_TRUE(ppaStubRegistry.liveClients.size() == 3);
	ClearCalls();

	PPA_TRUE(ppa.Deinitialization() == ResultStatus::ok);
	PPA_TRUE(CallsAre({ "ppa_unregister_client", "ppa_unregister_client", "ppa_unregister_client" }));
	PPA_TRUE(ppaStubRegistry.liveClients.empty());

	ClearCalls();
	PPA_TRUE(ppa.Deinitialization() == ResultStatus::ok);
	PPA_TRUE(ppaStubRegistry.calls.empty());
}


// After Deinitialization() the next FillOperation registers a fill client again and draws with it.
void TestFillRegistersAgainAfterDeinitialization() {
	ResetDriver();
	PPAAdapterESP ppa;
	static uint8 buffer[64] = {};
	PPA_TRUE(ppa.Fill(buffer, sizeof(buffer), 8, 8, PPAAdapter::Color(), PPAAdapterESP::FillColorFormat::RGB888) == ResultStatus::ok);
	PPA_TRUE(LiveCount(PPA_OPERATION_FILL) == 1);

	ppa.Deinitialization();
	PPA_TRUE(LiveCount(PPA_OPERATION_FILL) == 0);

	ClearCalls();
	PPA_TRUE(ppa.Fill(buffer, sizeof(buffer), 8, 8, PPAAdapter::Color(), PPAAdapterESP::FillColorFormat::RGB888) == ResultStatus::ok);
	PPA_TRUE(CallsAre({ "ppa_register_client", "ppa_do_fill" }));
	PPA_TRUE(LiveCount(PPA_OPERATION_FILL) == 1);
}


// Blend and scale-rotate-mirror also register their clients again after Deinitialization().
void TestBlendAndSrmRegisterAgainAfterDeinitialization() {
	ResetDriver();
	PPAAdapterESP ppa;
	RunEachOperation(ppa);
	ppa.Deinitialization();
	PPA_TRUE(LiveCount(PPA_OPERATION_BLEND) == 0);
	PPA_TRUE(LiveCount(PPA_OPERATION_SRM) == 0);

	ClearCalls();
	RunEachOperation(ppa);
	PPA_TRUE(LiveCount(PPA_OPERATION_FILL) == 1);
	PPA_TRUE(LiveCount(PPA_OPERATION_BLEND) == 1);
	PPA_TRUE(LiveCount(PPA_OPERATION_SRM) == 1);
	PPA_TRUE(CallsAre({
		"ppa_register_client", "ppa_do_fill",
		"ppa_register_client", "ppa_do_blend",
		"ppa_register_client", "ppa_do_scale_rotate_mirror"
	}));
}


// A failing before-hook returns its status and nothing is unregistered. Once the hook passes, a second call unregisters every
// client, so the adapter's destructor has nothing left to leak.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	PPAAdapterESP ppa;
	RunEachOperation(ppa);
	ClearCalls();

	ppa.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::error; };
	PPA_TRUE(ppa.Deinitialization() == ResultStatus::error);
	PPA_TRUE(ppaStubRegistry.calls.empty());
	PPA_TRUE(ppaStubRegistry.liveClients.size() == 3);

	ppa.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::ok; };
	PPA_TRUE(ppa.Deinitialization() == ResultStatus::ok);
	PPA_TRUE(ppaStubRegistry.liveClients.empty());
}


// The hooks run in order: before, the unregisters, then after.
void TestHooksRunInOrder() {
	ResetDriver();
	PPAAdapterESP ppa;
	RunEachOperation(ppa);
	ClearCalls();

	ppa.beforePeripheryDeinitialization = [] () -> ResultStatus {
		ppaStubRegistry.calls.push_back("before");
		return ResultStatus::ok;
	};
	ppa.afterPeripheryDeinitialization = [] () -> ResultStatus {
		ppaStubRegistry.calls.push_back("after");
		return ResultStatus::ok;
	};

	PPA_TRUE(ppa.Deinitialization() == ResultStatus::ok);
	PPA_TRUE(CallsAre({
		"before", "ppa_unregister_client", "ppa_unregister_client", "ppa_unregister_client", "after"
	}));
}


// A failing unregister returns error with that client and the ones after it kept. A second call releases them.
void TestFailingUnregisterKeepsRemainingClients() {
	ResetDriver();
	PPAAdapterESP ppa;
	RunEachOperation(ppa);

	ppaStubRegistry.failCall = "ppa_unregister_client";
	PPA_TRUE(ppa.Deinitialization() == ResultStatus::error);
	PPA_TRUE(ppaStubRegistry.liveClients.size() == 3);

	PPA_TRUE(ppa.Deinitialization() == ResultStatus::ok);
	PPA_TRUE(ppaStubRegistry.liveClients.empty());
}


// A failed register holds no client, so a later Deinitialization() makes no driver call.
void TestFailedRegisterHoldsNothing() {
	ResetDriver();
	PPAAdapterESP ppa;
	static uint8 buffer[64] = {};

	ppaStubRegistry.failCall = "ppa_register_client";
	PPA_TRUE(ppa.Fill(buffer, sizeof(buffer), 8, 8, PPAAdapter::Color(), PPAAdapterESP::FillColorFormat::RGB888) == ResultStatus::error);
	PPA_TRUE(ppaStubRegistry.liveClients.empty());

	ClearCalls();
	PPA_TRUE(ppa.Deinitialization() == ResultStatus::ok);
	PPA_TRUE(ppaStubRegistry.calls.empty());
}


// The destructor makes no driver call when no client is held, and unregisters the held ones otherwise.
void TestDestructorUnregistersOnlyWhenClientsHeld() {
	ResetDriver();
	{
		PPAAdapterESP never;
	}
	PPA_TRUE(ppaStubRegistry.calls.empty());

	ResetDriver();
	{
		PPAAdapterESP ppa;
		RunEachOperation(ppa);
		ClearCalls();
	}
	PPA_TRUE(ppaStubRegistry.liveClients.empty());
	PPA_TRUE(CallsAre({ "ppa_unregister_client", "ppa_unregister_client", "ppa_unregister_client" }));
}


// Deinitializing one adapter never unregisters the client of a second adapter.
void TestNeighbourClientIsUntouched() {
	ResetDriver();
	PPAAdapterESP first;
	PPAAdapterESP second;
	RunEachOperation(first);
	RunEachOperation(second);
	const void *secondFill = nullptr;
	for (const PpaClientRecord &record : ppaStubRegistry.liveClients) {
		if (record.operation == PPA_OPERATION_FILL) {
			secondFill = record.handle;
		}
	}
	ClearCalls();

	PPA_TRUE(first.Deinitialization() == ResultStatus::ok);
	for (const void *used : ppaStubRegistry.callHandles) {
		PPA_TRUE(used != secondFill);
	}
	PPA_TRUE(LiveCount(PPA_OPERATION_FILL) == 1);
}


}


int main() {
	TestDeinitializationUnregistersAllClients();
	TestFillRegistersAgainAfterDeinitialization();
	TestBlendAndSrmRegisterAgainAfterDeinitialization();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestFailingUnregisterKeepsRemainingClients();
	TestFailedRegisterHoldsNothing();
	TestDestructorUnregistersOnlyWhenClientsHeld();
	TestNeighbourClientIsUntouched();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPPADeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPPADeinitialization: all checks passed\n");
	return 0;
}
