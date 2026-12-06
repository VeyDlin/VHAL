#include <VHAL.h>
#include <driver/gpio.h>
#include <Adapter/Port/ESP32/Common/GPIOAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 GPIO adapter, against the GPIO stand-in in shim/driver/gpio.h. The pin is given
// back to the state gpio_reset_pin() documents: a GPIO with input and output disabled, the interrupt off and the pull-up on. The
// other pins of the port are not touched, and the ISR service stays installed. A GPIO adapter has no deinitializing destructor,
// so a local adapter that goes out of scope leaves its pin configured. Its interrupt handler is detached, so the driver never
// calls a destroyed adapter.

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestGPIODeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define GPIO_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


// Keeps the process-wide ISR service flag: the adapter installs the service once, and the stand-in must agree with it.
void ResetDriver() {
	bool isrInstalled = gpioStubRegistry.isrInstalled;
	gpioStubRegistry = {};
	gpioStubRegistry.isrInstalled = isrInstalled;
	hookLog.clear();
}


void ClearCalls() {
	gpioStubRegistry.calls.clear();
	gpioStubRegistry.callPins.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (gpioStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != gpioStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


GpioPinStub& Pin(int index) {
	return gpioStubRegistry.pins[static_cast<std::size_t>(index)];
}


// Exposes the output level the adapter keeps for its own checks.
class GPIOProbe : public GPIOAdapterESP {
public:
	GPIOProbe(uint8 gpioPin) : GPIOAdapterESP(gpioPin) { }

	bool OutputState() const {
		return outputState;
	}


	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


GPIOProbe::Parameters OutputParameters() {
	GPIOProbe::Parameters params;
	params.mode = GPIOProbe::Mode::Output;
	return params;
}


GPIOProbe::Parameters InterruptParameters() {
	GPIOProbe::Parameters params;
	params.mode = GPIOProbe::Mode::InterruptRising;
	return params;
}


// Output pin 4 and output pin 5 of one port. Only pin 4 is deinitialized, so pin 5 is the neighbour.
void TestDeinitializationResetsOnlyItsPin() {
	ResetDriver();
	GPIOProbe output4(4);
	GPIOProbe output5(5);
	output4.SetParameters(OutputParameters());
	output5.SetParameters(OutputParameters());
	ClearCalls();

	GPIO_TRUE(output4.Deinitialization() == ResultStatus::ok);
	GPIO_TRUE(Pin(4).mode == GPIO_MODE_DISABLE);
	GPIO_TRUE(Pin(4).pullUp == GPIO_PULLUP_ENABLE);
	GPIO_TRUE(Pin(4).pullDown == GPIO_PULLDOWN_DISABLE);
	GPIO_TRUE(Pin(4).interrupt == GPIO_INTR_DISABLE);
	GPIO_TRUE(Pin(5).mode == GPIO_MODE_INPUT_OUTPUT);
	GPIO_TRUE(Pin(5).pullUp == GPIO_PULLUP_DISABLE);
	GPIO_TRUE(CallsAre({ "gpio_reset_pin" }));
	GPIO_TRUE(gpioStubRegistry.callPins.size() == 1 && gpioStubRegistry.callPins[0] == 4);
	GPIO_TRUE(output4.State() == IAdapter::PeripheryState::deinitialized);
	GPIO_TRUE(output5.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the pin still configured. The after-hook sees the pin reset and the state deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	GPIOProbe output4(4);
	output4.SetParameters(OutputParameters());

	output4.beforePeripheryDeinitialization = [&output4]() -> ResultStatus {
		hookLog.push_back(Pin(4).mode == GPIO_MODE_INPUT_OUTPUT ? "before:configured" : "before:reset");
		GPIO_TRUE(output4.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	output4.afterPeripheryDeinitialization = [&output4]() -> ResultStatus {
		hookLog.push_back(Pin(4).mode == GPIO_MODE_DISABLE ? "after:reset" : "after:configured");
		GPIO_TRUE(output4.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	GPIO_TRUE(output4.Deinitialization() == ResultStatus::ok);
	GPIO_TRUE(hookLog.size() == 2);
	GPIO_TRUE(hookLog.size() == 2 && hookLog[0] == "before:configured");
	GPIO_TRUE(hookLog.size() == 2 && hookLog[1] == "after:reset");
}


// A failing before-hook returns its status with the pin and the state unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	GPIOProbe output4(4);
	output4.SetParameters(OutputParameters());
	output4.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	ClearCalls();

	GPIO_TRUE(output4.Deinitialization() == ResultStatus::error);
	GPIO_TRUE(gpioStubRegistry.calls.empty());
	GPIO_TRUE(Pin(4).mode == GPIO_MODE_INPUT_OUTPUT);
	GPIO_TRUE(output4.State() == IAdapter::PeripheryState::initialized);
}


// Two interrupt pins. The release detaches pin 4's handler only, and the ISR service stays installed.
void TestInterruptIsDetachedAndServiceKept() {
	ResetDriver();
	GPIOProbe interrupt4(4);
	GPIOProbe interrupt5(5);
	interrupt4.SetParameters(InterruptParameters());
	interrupt5.SetParameters(InterruptParameters());
	GPIO_TRUE(Pin(4).handler != nullptr);
	GPIO_TRUE(Pin(5).handler != nullptr);
	ClearCalls();

	GPIO_TRUE(interrupt4.Deinitialization() == ResultStatus::ok);
	GPIO_TRUE(Pin(4).handler == nullptr);
	GPIO_TRUE(Pin(4).interrupt == GPIO_INTR_DISABLE);
	GPIO_TRUE(Pin(5).handler != nullptr);
	GPIO_TRUE(Pin(5).interrupt == GPIO_INTR_POSEDGE);
	GPIO_TRUE(gpioStubRegistry.isrInstalled);
	GPIO_TRUE(CallsAre({ "gpio_reset_pin", "gpio_isr_handler_remove" }));
}


// A failed reset returns error with the handler and the state kept. A second call finishes the job.
void TestFailedResetKeepsInterruptAndState() {
	ResetDriver();
	GPIOProbe interrupt4(4);
	interrupt4.SetParameters(InterruptParameters());
	bool afterRan = false;
	interrupt4.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	gpioStubRegistry.failCall = "gpio_reset_pin";

	GPIO_TRUE(interrupt4.Deinitialization() == ResultStatus::error);
	GPIO_TRUE(Pin(4).handler != nullptr);
	GPIO_TRUE(interrupt4.State() == IAdapter::PeripheryState::initialized);
	GPIO_TRUE(!afterRan);

	GPIO_TRUE(interrupt4.Deinitialization() == ResultStatus::ok);
	GPIO_TRUE(Pin(4).handler == nullptr);
	GPIO_TRUE(interrupt4.State() == IAdapter::PeripheryState::deinitialized);
	GPIO_TRUE(afterRan);
}


// The output level is cleared with the pin, and SetParameters() configures the pin again.
void TestSetParametersAfterDeinitializationWorks() {
	ResetDriver();
	GPIOProbe output4(4);
	output4.SetParameters(OutputParameters());
	output4.SetState(true);
	GPIO_TRUE(output4.OutputState());
	GPIO_TRUE(output4.Deinitialization() == ResultStatus::ok);
	GPIO_TRUE(!output4.OutputState());

	GPIO_TRUE(output4.SetParameters(OutputParameters()) == ResultStatus::ok);
	GPIO_TRUE(output4.State() == IAdapter::PeripheryState::initialized);
	GPIO_TRUE(Pin(4).mode == GPIO_MODE_INPUT_OUTPUT);
}


// A local adapter that goes out of scope leaves its pin configured: the destructor does not call Deinitialization().
void TestDestructorLeavesThePinConfigured() {
	ResetDriver();
	{
		GPIOProbe local(4);
		local.SetParameters(OutputParameters());
		ClearCalls();
	}
	GPIO_TRUE(Pin(4).mode == GPIO_MODE_INPUT_OUTPUT);
	GPIO_TRUE(gpioStubRegistry.calls.empty());
}


// A local interrupt adapter that goes out of scope detaches its own handler, and nothing else.
void TestDestructorDetachesItsInterruptOnly() {
	ResetDriver();
	{
		GPIOProbe local(4);
		local.SetParameters(InterruptParameters());
		ClearCalls();
	}
	GPIO_TRUE(Pin(4).handler == nullptr);
	GPIO_TRUE(Pin(4).mode == GPIO_MODE_INPUT);
	GPIO_TRUE(Pin(4).interrupt == GPIO_INTR_POSEDGE);
	GPIO_TRUE(CallsAre({ "gpio_isr_handler_remove" }));
}


}


int main() {
	TestDeinitializationResetsOnlyItsPin();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestInterruptIsDetachedAndServiceKept();
	TestFailedResetKeepsInterruptAndState();
	TestSetParametersAfterDeinitializationWorks();
	TestDestructorLeavesThePinConfigured();
	TestDestructorDetachesItsInterruptOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestGPIODeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestGPIODeinitialization: all checks passed\n");
	return 0;
}
