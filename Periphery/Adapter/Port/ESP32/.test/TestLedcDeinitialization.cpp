#include <VHAL.h>
#include <soc/soc_caps.h>
#include <driver/ledc.h>
#include <Adapter/Port/ESP32/Common/LedcAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 LEDC adapter, against the driver stub in shim/driver/ledc.h. The stub records
// each channel call in order. Deinitialization() must end this adapter's own fade, clear its fade-end callback before its
// channels go idle, stop only its own channels, and leave the shared fade service and the timer alone.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestLEDCDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define LEDC_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	ledcStubRegistry = {};
}


void ClearCalls() {
	ledcStubRegistry.calls.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (ledcStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != ledcStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


bool HasCall(const std::string& name) {
	for (const std::string& call : ledcStubRegistry.calls) {
		if (call == name) {
			return true;
		}
	}

	return false;
}


// Makes an adapter on timer 0 and low speed mode, with a 13-bit duty, channel 0 on pin 2 and channel 1 on pin 3.
void SetUpAdapter(LedcAdapterESP& led) {
	LedcAdapter::Parameters params;
	params.dutyResolution = LedcAdapterESP::Resolution::B13;
	led.SetParameters(params);

	LedcAdapter::ChannelConfig config0;
	config0.channel = LedcAdapterESP::Channel::C0;
	config0.pin = 2;
	led.AddChannel(config0);

	LedcAdapter::ChannelConfig config1;
	config1.channel = LedcAdapterESP::Channel::C1;
	config1.pin = 3;
	led.AddChannel(config1);
}


// Stops the channels in the order they were added, and every operation then returns noInit.
void TestDeinitializationStopsOwnChannels() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	ClearCalls();

	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(CallsAre({ "ledc_stop 0", "ledc_stop 1" }));

	LedcAdapter::ChannelConfig config2;
	config2.channel = LedcAdapterESP::Channel::C2;
	config2.pin = 4;
	LEDC_TRUE(led.AddChannel(config2) == ResultStatus::noInit);
	LEDC_TRUE(led.SetDuty(LedcAdapterESP::Channel::C0, 10) == ResultStatus::noInit);
	LEDC_TRUE(led.SetFrequency(1000) == ResultStatus::noInit);
	LEDC_TRUE(led.FadeTo(LedcAdapterESP::Channel::C0, 100, 10) == ResultStatus::noInit);
	LEDC_TRUE(led.Stop(LedcAdapterESP::Channel::C0) == ResultStatus::noInit);
}


// The fade service is shared by the whole driver, so Deinitialization() never uninstalls it, and a later FadeTo() still works.
void TestFadeServiceIsKept() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	LEDC_TRUE(led.FadeTo(LedcAdapterESP::Channel::C1, 100, 10) == ResultStatus::ok);
	ClearCalls();

	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(!HasCall("ledc_fade_func_uninstall"));

	LedcAdapter::Parameters params;
	params.dutyResolution = LedcAdapterESP::Resolution::B13;
	LEDC_TRUE(led.SetParameters(params) == ResultStatus::ok);
	LedcAdapter::ChannelConfig config0;
	config0.channel = LedcAdapterESP::Channel::C0;
	config0.pin = 2;
	LEDC_TRUE(led.AddChannel(config0) == ResultStatus::ok);
	LEDC_TRUE(led.FadeTo(LedcAdapterESP::Channel::C0, 100, 10) == ResultStatus::ok);
	LEDC_TRUE(!HasCall("ledc_fade_func_uninstall"));
}


// A fade this adapter started on channel 1 is ended before the channels go idle. Channel 0 never faded, so it gets no fade call.
void TestFadeInFlightIsEndedFirst() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	LEDC_TRUE(led.FadeTo(LedcAdapterESP::Channel::C1, 100, 10) == ResultStatus::ok);
	ClearCalls();

	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(CallsAre({ "ledc_fade_stop 1", "ledc_stop 0", "ledc_stop 1" }));
}


// The fade-end callback is cleared in the driver before the channels are stopped, so the fade interrupt cannot call into the
// adapter afterwards.
void TestFadeEndCallbackClearedBeforeStop() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	led.SetOnFadeEnd([](LedcAdapter::ChannelOption) { });
	LEDC_TRUE(led.FadeTo(LedcAdapterESP::Channel::C0, 100, 10) == ResultStatus::ok);
	LEDC_TRUE(ledcStubRegistry.fadeCallback[LEDC_LOW_SPEED_MODE][LEDC_CHANNEL_0] != nullptr);
	ClearCalls();

	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(CallsAre({ "ledc_fade_stop 0", "ledc_cb_register 0", "ledc_stop 0", "ledc_stop 1" }));
	LEDC_TRUE(ledcStubRegistry.fadeCallback[LEDC_LOW_SPEED_MODE][LEDC_CHANNEL_0] == nullptr);
	LEDC_TRUE(ledcStubRegistry.argument[LEDC_LOW_SPEED_MODE][LEDC_CHANNEL_0] == nullptr);
}


// A failing fade stop returns error with the callback still registered and the state unchanged. A second call finishes the job.
void TestFailingFadeStopKeepsState() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	led.SetOnFadeEnd([](LedcAdapter::ChannelOption) { });
	LEDC_TRUE(led.FadeTo(LedcAdapterESP::Channel::C0, 100, 10) == ResultStatus::ok);

	bool afterRan = false;
	led.afterPeripheryDeinitialization = [&afterRan] () -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};

	ledcStubRegistry.failCall = "ledc_fade_stop";
	LEDC_TRUE(led.Deinitialization() == ResultStatus::error);
	LEDC_TRUE(!afterRan);
	LEDC_TRUE(ledcStubRegistry.fadeCallback[LEDC_LOW_SPEED_MODE][LEDC_CHANNEL_0] != nullptr);
	LEDC_TRUE(led.SetDuty(LedcAdapterESP::Channel::C0, 10) == ResultStatus::ok);

	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(afterRan);
	LEDC_TRUE(ledcStubRegistry.fadeCallback[LEDC_LOW_SPEED_MODE][LEDC_CHANNEL_0] == nullptr);
}


// A failing channel stop returns error and keeps the channel list, so a second call stops every channel again.
void TestFailingStopKeepsChannels() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	ClearCalls();

	ledcStubRegistry.failCall = "ledc_stop";
	LEDC_TRUE(led.Deinitialization() == ResultStatus::error);
	LEDC_TRUE(led.SetDuty(LedcAdapterESP::Channel::C1, 10) == ResultStatus::ok);

	ClearCalls();
	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(CallsAre({ "ledc_stop 0", "ledc_stop 1" }));
}


// The hooks run in order: before, the channel stops, then after.
void TestHooksRunInOrder() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	ClearCalls();

	led.beforePeripheryDeinitialization = [] () -> ResultStatus {
		ledcStubRegistry.calls.push_back("before");
		return ResultStatus::ok;
	};
	led.afterPeripheryDeinitialization = [] () -> ResultStatus {
		ledcStubRegistry.calls.push_back("after");
		return ResultStatus::ok;
	};

	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(CallsAre({ "before", "ledc_stop 0", "ledc_stop 1", "after" }));
}


// A failing before-hook returns its status and nothing is changed.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	ClearCalls();

	led.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::error; };
	LEDC_TRUE(led.Deinitialization() == ResultStatus::error);
	LEDC_TRUE(ledcStubRegistry.calls.empty());
	LEDC_TRUE(led.SetDuty(LedcAdapterESP::Channel::C0, 10) == ResultStatus::ok);
}


// SetParameters() after Deinitialization() configures the timer again, and channels can be added and driven.
void TestSetParametersAfterDeinitializationWorks() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);
	led.Deinitialization();

	LedcAdapter::Parameters params;
	params.dutyResolution = LedcAdapterESP::Resolution::B13;
	LEDC_TRUE(led.SetParameters(params) == ResultStatus::ok);
	LedcAdapter::ChannelConfig config0;
	config0.channel = LedcAdapterESP::Channel::C0;
	config0.pin = 2;
	LEDC_TRUE(led.AddChannel(config0) == ResultStatus::ok);
	LEDC_TRUE(led.SetDuty(LedcAdapterESP::Channel::C0, 10) == ResultStatus::ok);
}


// A SetParameters() that fails leaves an initialized adapter initialized (rule 3b): Deinitialization() still runs and succeeds.
void TestFailedSetParametersKeepsState() {
	ResetDriver();
	LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(led);

	ledcStubRegistry.failCall = "ledc_timer_config";
	LedcAdapter::Parameters params;
	params.dutyResolution = LedcAdapterESP::Resolution::B13;
	LEDC_TRUE(led.SetParameters(params) == ResultStatus::error);

	LEDC_TRUE(led.Deinitialization() == ResultStatus::ok);
	LedcAdapter::ChannelConfig config0;
	config0.channel = LedcAdapterESP::Channel::C0;
	config0.pin = 2;
	LEDC_TRUE(led.AddChannel(config0) == ResultStatus::noInit);
}


// A never-initialized adapter's destructor stops the channels it added, and clears nothing else. An initialized one runs its
// deinitialization. A deinitialized one makes no call on destruction.
void TestDestructorFollowsState() {
	ResetDriver();
	{
		LedcAdapterESP never(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
		LedcAdapter::ChannelConfig config0;
		config0.channel = LedcAdapterESP::Channel::C0;
		config0.pin = 2;
		never.AddChannel(config0);
		ClearCalls();
	}
	LEDC_TRUE(CallsAre({ "ledc_stop 0" }));

	ResetDriver();
	{
		LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
		SetUpAdapter(led);
		ClearCalls();
	}
	LEDC_TRUE(CallsAre({ "ledc_stop 0", "ledc_stop 1" }));

	ResetDriver();
	{
		LedcAdapterESP led(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
		SetUpAdapter(led);
		led.Deinitialization();
		ClearCalls();
	}
	LEDC_TRUE(ledcStubRegistry.calls.empty());
}


// Deinitializing one adapter leaves the channel of a second adapter untouched.
void TestNeighbourChannelIsUntouched() {
	ResetDriver();
	LedcAdapterESP first(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	LedcAdapterESP second(LedcAdapterESP::Timer::T0, LedcAdapterESP::SpeedMode::Low);
	SetUpAdapter(first);

	LedcAdapter::Parameters params;
	params.dutyResolution = LedcAdapterESP::Resolution::B13;
	second.SetParameters(params);
	LedcAdapter::ChannelConfig config2;
	config2.channel = LedcAdapterESP::Channel::C2;
	config2.pin = 4;
	second.AddChannel(config2);
	ClearCalls();

	LEDC_TRUE(first.Deinitialization() == ResultStatus::ok);
	LEDC_TRUE(!HasCall("ledc_stop 2"));
	LEDC_TRUE(second.SetDuty(LedcAdapterESP::Channel::C2, 5) == ResultStatus::ok);
}


}


int main() {
	TestDeinitializationStopsOwnChannels();
	TestFadeServiceIsKept();
	TestFadeInFlightIsEndedFirst();
	TestFadeEndCallbackClearedBeforeStop();
	TestFailingFadeStopKeepsState();
	TestFailingStopKeepsChannels();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestSetParametersAfterDeinitializationWorks();
	TestFailedSetParametersKeepsState();
	TestDestructorFollowsState();
	TestNeighbourChannelIsUntouched();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestLEDCDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestLEDCDeinitialization: all checks passed\n");
	return 0;
}
