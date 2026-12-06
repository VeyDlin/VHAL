#include <VHAL.h>
#include <driver/i2c_master.h>
#include <Adapter/Port/ESP32/Common/I2CAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 I2C adapter, against the master model in shim/driver/i2c_master.h. The adapter
// removes the devices it attached, then deletes the bus it created. A bus another owner created on the same port is not the
// adapter's, so it is left alone. A failed call returns error with the handles it has not released kept.

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2CDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define I2C_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	for (i2c_master_bus_t &bus : i2cStubRegistry.buses) {
		bus = i2c_master_bus_t();
	}
	for (i2c_master_dev_t &device : i2cStubRegistry.devices) {
		device = i2c_master_dev_t();
	}
	i2cStubRegistry.calls.clear();
	i2cStubRegistry.failCall = nullptr;
	hookLog.clear();
}


void ClearCalls() {
	i2cStubRegistry.calls.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (i2cStubRegistry.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != i2cStubRegistry.calls[i]) {
			return false;
		}
	}

	return true;
}


int BusCount() {
	int count = 0;
	for (const i2c_master_bus_t &bus : i2cStubRegistry.buses) {
		if (bus.inUse) {
			count++;
		}
	}
	return count;
}


int DeviceCount() {
	int count = 0;
	for (const i2c_master_dev_t &device : i2cStubRegistry.devices) {
		if (device.inUse) {
			count++;
		}
	}
	return count;
}


// Exposes the state the adapter keeps for its own checks.
class I2CProbe : public I2CAdapterESP {
public:
	I2CProbe(i2c_port_num_t i2cPort, int sda, int scl) : I2CAdapterESP(i2cPort, sda, scl) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// Writes one byte to a device, which attaches the device to the bus on first use.
void AttachDevice(I2CProbe& i2c, uint8 device) {
	uint8 data[2] = { 0x11, 0x22 };
	I2C_TRUE(i2c.WriteByteArray(device, 0x00, 1, data, 2) == ResultStatus::ok);
}


// Removes both attached devices first, then deletes the bus. The order is the one the driver requires.
void TestDeinitializationRemovesDevicesThenBus() {
	ResetDriver();
	I2CProbe i2c(I2C_NUM_0, 4, 5);
	I2C_TRUE(i2c.SetParameters(I2CProbe::Parameters()) == ResultStatus::ok);
	AttachDevice(i2c, 0x50);
	AttachDevice(i2c, 0x51);
	I2C_TRUE(DeviceCount() == 2);
	ClearCalls();

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::ok);
	I2C_TRUE(DeviceCount() == 0);
	I2C_TRUE(BusCount() == 0);
	I2C_TRUE(CallsAre({ "i2c_master_bus_rm_device", "i2c_master_bus_rm_device", "i2c_del_master_bus" }));
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::deinitialized);
}


// A device that cannot be removed returns error with that device and the bus kept, and the state. A second call finishes.
void TestFailedDeviceRemovalKeepsDevicesAndState() {
	ResetDriver();
	I2CProbe i2c(I2C_NUM_0, 4, 5);
	i2c.SetParameters(I2CProbe::Parameters());
	AttachDevice(i2c, 0x50);
	AttachDevice(i2c, 0x51);
	bool afterRan = false;
	i2c.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	i2cStubRegistry.failCall = "i2c_master_bus_rm_device";

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::error);
	I2C_TRUE(DeviceCount() == 2);
	I2C_TRUE(BusCount() == 1);
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::initialized);
	I2C_TRUE(!afterRan);

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::ok);
	I2C_TRUE(DeviceCount() == 0);
	I2C_TRUE(BusCount() == 0);
	I2C_TRUE(afterRan);
}


// A bus that cannot be deleted returns error with the devices already removed and the bus kept. A second call deletes the bus.
void TestFailedBusDeleteKeepsBusAndState() {
	ResetDriver();
	I2CProbe i2c(I2C_NUM_0, 4, 5);
	i2c.SetParameters(I2CProbe::Parameters());
	AttachDevice(i2c, 0x50);
	i2cStubRegistry.failCall = "i2c_del_master_bus";

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::error);
	I2C_TRUE(DeviceCount() == 0);
	I2C_TRUE(BusCount() == 1);
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::initialized);

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::ok);
	I2C_TRUE(BusCount() == 0);
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::deinitialized);
}


// A bus that another owner created on the port makes SetParameters() fail. The adapter holds nothing, so Deinitialization() leaves
// that bus as it is.
void TestBusOfAnotherOwnerIsLeft() {
	ResetDriver();
	i2c_master_bus_config_t busConfig = {};
	busConfig.i2c_port = I2C_NUM_0;
	i2c_master_bus_handle_t otherBus = nullptr;
	I2C_TRUE(i2c_new_master_bus(&busConfig, &otherBus) == ESP_OK);

	I2CProbe i2c(I2C_NUM_0, 4, 5);
	I2C_TRUE(i2c.SetParameters(I2CProbe::Parameters()) == ResultStatus::error);
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::notInitialized);
	ClearCalls();

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::ok);
	I2C_TRUE(BusCount() == 1);
	I2C_TRUE(i2cStubRegistry.calls.empty());
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::deinitialized);
}


// Two adapters on two ports. Releasing one leaves the other's bus and its device.
void TestNeighbourPortIsUntouched() {
	ResetDriver();
	I2CProbe i2c0(I2C_NUM_0, 4, 5);
	I2CProbe i2c1(I2C_NUM_1, 6, 7);
	i2c0.SetParameters(I2CProbe::Parameters());
	i2c1.SetParameters(I2CProbe::Parameters());
	AttachDevice(i2c0, 0x50);
	AttachDevice(i2c1, 0x51);

	I2C_TRUE(i2c0.Deinitialization() == ResultStatus::ok);
	I2C_TRUE(BusCount() == 1);
	I2C_TRUE(DeviceCount() == 1);
	I2C_TRUE(i2c1.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the device still attached. The after-hook sees the bus deleted and the state deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	I2CProbe i2c(I2C_NUM_0, 4, 5);
	i2c.SetParameters(I2CProbe::Parameters());
	AttachDevice(i2c, 0x50);

	i2c.beforePeripheryDeinitialization = [&i2c]() -> ResultStatus {
		hookLog.push_back(DeviceCount() == 1 ? "before:attached" : "before:released");
		I2C_TRUE(i2c.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	i2c.afterPeripheryDeinitialization = [&i2c]() -> ResultStatus {
		hookLog.push_back(BusCount() == 0 ? "after:released" : "after:held");
		I2C_TRUE(i2c.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::ok);
	I2C_TRUE(hookLog.size() == 2);
	I2C_TRUE(hookLog.size() == 2 && hookLog[0] == "before:attached");
	I2C_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the device, the bus and the state unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	I2CProbe i2c(I2C_NUM_0, 4, 5);
	i2c.SetParameters(I2CProbe::Parameters());
	AttachDevice(i2c, 0x50);
	i2c.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	ClearCalls();

	I2C_TRUE(i2c.Deinitialization() == ResultStatus::error);
	I2C_TRUE(i2cStubRegistry.calls.empty());
	I2C_TRUE(DeviceCount() == 1);
	I2C_TRUE(BusCount() == 1);
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::initialized);
}


// Transfers return noInit until the next SetParameters(), which brings the bus back and the transfers work again.
void TestTransfersRefuseThenWorkAgain() {
	ResetDriver();
	I2CProbe i2c(I2C_NUM_0, 4, 5);
	i2c.SetParameters(I2CProbe::Parameters());
	uint8 data[2] = { 0x11, 0x22 };
	I2C_TRUE(i2c.Deinitialization() == ResultStatus::ok);

	I2C_TRUE(i2c.CheckDevice(0x50) == ResultStatus::noInit);
	I2C_TRUE(i2c.WriteByteArray(0x50, 0x00, 1, data, 2) == ResultStatus::noInit);
	I2C_TRUE(i2c.ReadByteArray(0x50, 0x00, 1, data, 2) == ResultStatus::noInit);

	I2C_TRUE(i2c.SetParameters(I2CProbe::Parameters()) == ResultStatus::ok);
	I2C_TRUE(i2c.State() == IAdapter::PeripheryState::initialized);
	I2C_TRUE(i2c.WriteByteArray(0x50, 0x00, 1, data, 2) == ResultStatus::ok);
}


// A never-initialized adapter's destructor deletes nothing. An initialized one removes its devices and deletes its bus.
void TestDestructorReleasesOnlyAnInitializedAdapter() {
	ResetDriver();
	{
		I2CProbe neverInitialized(I2C_NUM_0, 4, 5);
		ClearCalls();
	}
	I2C_TRUE(i2cStubRegistry.calls.empty());

	ResetDriver();
	{
		I2CProbe initialized(I2C_NUM_0, 4, 5);
		initialized.SetParameters(I2CProbe::Parameters());
		AttachDevice(initialized, 0x50);
	}
	I2C_TRUE(DeviceCount() == 0);
	I2C_TRUE(BusCount() == 0);
}


}


int main() {
	TestDeinitializationRemovesDevicesThenBus();
	TestFailedDeviceRemovalKeepsDevicesAndState();
	TestFailedBusDeleteKeepsBusAndState();
	TestBusOfAnotherOwnerIsLeft();
	TestNeighbourPortIsUntouched();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestTransfersRefuseThenWorkAgain();
	TestDestructorReleasesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2CDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2CDeinitialization: all checks passed\n");
	return 0;
}
