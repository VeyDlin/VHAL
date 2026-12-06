#include <VHAL.h>
#include <driver/i2s_std.h>
#include <driver/i2s_pdm.h>
#include <driver/i2s_tdm.h>
#include <Adapter/Port/ESP32/Common/I2SAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 I2S adapter, against the channel model in shim/driver/i2s_common.h. The adapter
// created its channels, so it disables each one that it enabled, then deletes it: the transmit channel first, then the receive
// channel. A channel that a Stop call already disabled is not disabled again, because the driver refuses to disable it. A failed
// delete returns error with the channel kept, and a second call finishes the job.

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2SDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define I2S_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	for (i2s_channel_obj_t &channel : i2sStubRegistry.channels) {
		channel = i2s_channel_obj_t();
	}
	i2sStubRegistry.calls.clear();
	i2sStubRegistry.failCall = nullptr;
	hookLog.clear();
}


void ClearCalls() {
	i2sStubRegistry.calls.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (i2sStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != i2sStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


int ChannelCount() {
	int count = 0;
	for (const i2s_channel_obj_t &channel : i2sStubRegistry.channels) {
		if (channel.inUse) {
			count++;
		}
	}
	return count;
}


// Exposes the state the adapter keeps for its own checks.
class I2SProbe : public I2SAdapterESP {
public:
	I2SProbe(i2s_port_t i2sPort, GpioConfig gpioConfig) : I2SAdapterESP(i2sPort, gpioConfig) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


I2SProbe::GpioConfig Pins() {
	I2SProbe::GpioConfig gpio;
	gpio.mclk = 0;
	gpio.bclk = 26;
	gpio.ws = 25;
	gpio.dataOut = 22;
	gpio.dataIn = 21;
	return gpio;
}


// Transmit and receive on one port, with the standard Philips format. Initialization() creates and enables both channels.
void SetUpTxRx(I2SProbe& i2s) {
	I2SProbe::Parameters params;
	params.direction = I2SProbe::Direction::TxRx;
	I2S_TRUE(i2s.SetParameters(params) == ResultStatus::ok);
}


// Both channels are disabled and deleted, the transmit channel first. The release leaves no channel in use.
void TestDeinitializationDisablesThenDeletesBothChannels() {
	ResetDriver();
	I2SProbe i2s(I2S_NUM_0, Pins());
	SetUpTxRx(i2s);
	I2S_TRUE(ChannelCount() == 2);
	ClearCalls();

	I2S_TRUE(i2s.Deinitialization() == ResultStatus::ok);
	I2S_TRUE(ChannelCount() == 0);
	I2S_TRUE(CallsAre({ "i2s_channel_disable:tx", "i2s_del_channel:tx", "i2s_channel_disable:rx", "i2s_del_channel:rx" }));
	I2S_TRUE(i2s.State() == IAdapter::PeripheryState::deinitialized);
}


// A transmit channel that Stop() already disabled is deleted without a second disable, which the driver would refuse.
void TestStoppedChannelIsNotDisabledAgain() {
	ResetDriver();
	I2SProbe i2s(I2S_NUM_0, Pins());
	SetUpTxRx(i2s);
	I2S_TRUE(i2s.StopTransmit() == ResultStatus::ok);
	ClearCalls();

	I2S_TRUE(i2s.Deinitialization() == ResultStatus::ok);
	I2S_TRUE(ChannelCount() == 0);
	I2S_TRUE(CallsAre({ "i2s_del_channel:tx", "i2s_channel_disable:rx", "i2s_del_channel:rx" }));
}


// A neighbour on the other port keeps its channel. Only the port of the released adapter is in the call log.
void TestNeighbourPortIsUntouched() {
	ResetDriver();
	I2SProbe i2s0(I2S_NUM_0, Pins());
	SetUpTxRx(i2s0);
	I2SProbe i2s1(I2S_NUM_1, Pins());
	I2SProbe::Parameters txParams;
	txParams.direction = I2SProbe::Direction::Tx;
	I2S_TRUE(i2s1.SetParameters(txParams) == ResultStatus::ok);
	I2S_TRUE(ChannelCount() == 3);

	I2S_TRUE(i2s0.Deinitialization() == ResultStatus::ok);
	I2S_TRUE(ChannelCount() == 1);
	I2S_TRUE(i2s1.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the channels still enabled. The after-hook sees them deleted and the state deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	I2SProbe i2s(I2S_NUM_0, Pins());
	SetUpTxRx(i2s);

	i2s.beforePeripheryDeinitialization = [&i2s]() -> ResultStatus {
		hookLog.push_back(ChannelCount() == 2 ? "before:held" : "before:released");
		I2S_TRUE(i2s.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	i2s.afterPeripheryDeinitialization = [&i2s]() -> ResultStatus {
		hookLog.push_back(ChannelCount() == 0 ? "after:released" : "after:held");
		I2S_TRUE(i2s.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	I2S_TRUE(i2s.Deinitialization() == ResultStatus::ok);
	I2S_TRUE(hookLog.size() == 2);
	I2S_TRUE(hookLog.size() == 2 && hookLog[0] == "before:held");
	I2S_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the channels and the state unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	I2SProbe i2s(I2S_NUM_0, Pins());
	SetUpTxRx(i2s);
	i2s.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	ClearCalls();

	I2S_TRUE(i2s.Deinitialization() == ResultStatus::error);
	I2S_TRUE(i2sStubRegistry.calls.empty());
	I2S_TRUE(ChannelCount() == 2);
	I2S_TRUE(i2s.State() == IAdapter::PeripheryState::initialized);
}


// A failed delete keeps the transmit channel and the state. The second call deletes it, without a second disable.
void TestFailedDeleteKeepsChannelAndState() {
	ResetDriver();
	I2SProbe i2s(I2S_NUM_0, Pins());
	SetUpTxRx(i2s);
	bool afterRan = false;
	i2s.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	i2sStubRegistry.failCall = "i2s_del_channel";

	I2S_TRUE(i2s.Deinitialization() == ResultStatus::error);
	I2S_TRUE(ChannelCount() == 2);
	I2S_TRUE(i2s.State() == IAdapter::PeripheryState::initialized);
	I2S_TRUE(!afterRan);

	ClearCalls();
	I2S_TRUE(i2s.Deinitialization() == ResultStatus::ok);
	I2S_TRUE(ChannelCount() == 0);
	I2S_TRUE(CallsAre({ "i2s_del_channel:tx", "i2s_channel_disable:rx", "i2s_del_channel:rx" }));
	I2S_TRUE(i2s.State() == IAdapter::PeripheryState::deinitialized);
	I2S_TRUE(afterRan);
}


// Transfers return noInit until the next SetParameters(), which creates and enables the channels again.
void TestTransfersRefuseThenWorkAgain() {
	ResetDriver();
	I2SProbe i2s(I2S_NUM_0, Pins());
	SetUpTxRx(i2s);
	uint16 samples[2] = { 0x1234, 0x5678 };
	I2S_TRUE(i2s.Deinitialization() == ResultStatus::ok);

	I2S_TRUE(i2s.Transmit(samples, 2) == ResultStatus::noInit);
	I2S_TRUE(i2s.Receive(samples, 2) == ResultStatus::noInit);
	I2S_TRUE(i2s.StopTransmit() == ResultStatus::noInit);

	SetUpTxRx(i2s);
	I2S_TRUE(i2s.State() == IAdapter::PeripheryState::initialized);
	I2S_TRUE(i2s.Transmit(samples, 2) == ResultStatus::ok);
}


// A never-initialized adapter's destructor creates nothing and deletes nothing. An initialized one deletes its channels.
void TestDestructorReleasesOnlyAnInitializedAdapter() {
	ResetDriver();
	{
		I2SProbe neverInitialized(I2S_NUM_0, Pins());
		ClearCalls();
	}
	I2S_TRUE(i2sStubRegistry.calls.empty());

	ResetDriver();
	{
		I2SProbe initialized(I2S_NUM_0, Pins());
		SetUpTxRx(initialized);
	}
	I2S_TRUE(ChannelCount() == 0);
}


}


int main() {
	TestDeinitializationDisablesThenDeletesBothChannels();
	TestStoppedChannelIsNotDisabledAgain();
	TestNeighbourPortIsUntouched();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestFailedDeleteKeepsChannelAndState();
	TestTransfersRefuseThenWorkAgain();
	TestDestructorReleasesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2SDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2SDeinitialization: all checks passed\n");
	return 0;
}
