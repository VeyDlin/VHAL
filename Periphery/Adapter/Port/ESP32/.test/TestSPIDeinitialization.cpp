#include <VHAL.h>
#include <driver/spi_master.h>
#include <Adapter/Port/ESP32/Common/SPIAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 SPI adapter, against the SPI master model in shim/driver/spi_master.h. The adapter
// removes its device, and frees the bus only when it created the bus. A bus that another owner initialized is left allocated. A
// chip-select window that is still open is closed before the device goes. A failed call returns error with the handles it has not
// released kept, so a second call finishes the job.

namespace {


int failureCount = 0;
std::vector<std::string> hookLog;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSPIDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define SPI_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	ResetSpiMasterModel();
	hookLog.clear();
}


bool HostInitialized(spi_host_device_t host) {
	return spiMasterModel.hosts[static_cast<size_t>(host)].initialized;
}


int DevicesInUse() {
	int count = 0;
	for (const spi_device_t &device : spiMasterModel.devices) {
		if (device.inUse) {
			count++;
		}
	}
	return count;
}


// Exposes the state the adapter keeps for its own checks.
class SPIProbe : public SPIAdapterESP {
public:
	SPIProbe(spi_host_device_t spiHost, int mosi, int miso, int sclk, int cs = -1) : SPIAdapterESP(spiHost, mosi, miso, sclk, cs) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// Master, full duplex, on SPI2 with the pins of the other SPI tests. A chip-select pin of -1 leaves CS to the driver.
void SetUpAdapter(SPIProbe& spi) {
	SPIProbe::Parameters parameters;
	parameters.mode = SPIProbe::Mode::Master;
	parameters.direction = SPIProbe::Direction::TxRx;
	parameters.clockPolarity = SPIProbe::ClockPolarity::Low;
	parameters.clockPhase = SPIProbe::ClockPhase::Edge1;
	parameters.firstBit = SPIProbe::FirstBit::MSB;
	parameters.maxSpeedHz = 1000000;

	Result<uint32> status = spi.SetParameters(parameters);
	SPI_TRUE(status.IsOk());
}


// The adapter's own bus and device: the device is removed and the bus freed.
void TestDeinitializationRemovesDeviceAndFreesItsBus() {
	ResetDriver();
	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	SPI_TRUE(HostInitialized(SPI2_HOST));
	SPI_TRUE(DevicesInUse() == 1);

	SPI_TRUE(spi.Deinitialization() == ResultStatus::ok);
	SPI_TRUE(DevicesInUse() == 0);
	SPI_TRUE(!HostInitialized(SPI2_HOST));
	SPI_TRUE(!spiMasterModel.removedWhileAcquired);
	SPI_TRUE(spi.State() == IAdapter::PeripheryState::deinitialized);
}


// The bus was initialized by another owner before SetParameters(). The adapter does not own it, so Deinitialization() removes the
// device and leaves the bus allocated.
void TestBusOfAnotherOwnerIsLeft() {
	ResetDriver();
	spi_bus_config_t busConfig = {};
	busConfig.max_transfer_sz = 4096;
	SPI_TRUE(spi_bus_initialize(SPI2_HOST, &busConfig, 0) == ESP_OK);

	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	SPI_TRUE(DevicesInUse() == 1);

	SPI_TRUE(spi.Deinitialization() == ResultStatus::ok);
	SPI_TRUE(DevicesInUse() == 0);
	SPI_TRUE(HostInitialized(SPI2_HOST));
}


// A chip-select window the adapter left open is closed, and the bus released, before the device is removed.
void TestOpenWindowIsClosedBeforeDeinitialization() {
	ResetDriver();
	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	uint8 data[2] = { 0x71, 0x72 };
	spi.Continuous(true);
	SPI_TRUE(spi.WriteArray(data, 2) == ResultStatus::ok);

	SPI_TRUE(spi.Deinitialization() == ResultStatus::ok);
	SPI_TRUE(spiMasterModel.windows.size() == 1);
	if (spiMasterModel.windows.size() == 1) {
		SPI_TRUE(spiMasterModel.windows[0].closed);
	}
	SPI_TRUE(spiMasterModel.releaseCount == 1);
	SPI_TRUE(!spiMasterModel.removedWhileAcquired);
	SPI_TRUE(!HostInitialized(SPI2_HOST));
}


// The before-hook sees the device still in use. The after-hook sees the device removed and the state deinitialized.
void TestHooksRunInOrder() {
	ResetDriver();
	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);

	spi.beforePeripheryDeinitialization = [&spi]() -> ResultStatus {
		hookLog.push_back(DevicesInUse() == 1 ? "before:held" : "before:released");
		SPI_TRUE(spi.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	spi.afterPeripheryDeinitialization = [&spi]() -> ResultStatus {
		hookLog.push_back(DevicesInUse() == 0 ? "after:released" : "after:held");
		SPI_TRUE(spi.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	SPI_TRUE(spi.Deinitialization() == ResultStatus::ok);
	SPI_TRUE(hookLog.size() == 2);
	SPI_TRUE(hookLog.size() == 2 && hookLog[0] == "before:held");
	SPI_TRUE(hookLog.size() == 2 && hookLog[1] == "after:released");
}


// A failing before-hook returns its status with the device, the bus and the state unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetDriver();
	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	spi.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	SPI_TRUE(spi.Deinitialization() == ResultStatus::error);
	SPI_TRUE(DevicesInUse() == 1);
	SPI_TRUE(HostInitialized(SPI2_HOST));
	SPI_TRUE(spi.State() == IAdapter::PeripheryState::initialized);
}


// A failed device removal keeps the device and the state, and the after-hook does not run. A second call removes the device.
void TestFailedDeviceRemovalKeepsDeviceAndState() {
	ResetDriver();
	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	bool afterRan = false;
	spi.afterPeripheryDeinitialization = [&afterRan]() -> ResultStatus {
		afterRan = true;
		return ResultStatus::ok;
	};
	spiMasterModel.failCall = "spi_bus_remove_device";

	SPI_TRUE(spi.Deinitialization() == ResultStatus::error);
	SPI_TRUE(DevicesInUse() == 1);
	SPI_TRUE(HostInitialized(SPI2_HOST));
	SPI_TRUE(spi.State() == IAdapter::PeripheryState::initialized);
	SPI_TRUE(!afterRan);

	SPI_TRUE(spi.Deinitialization() == ResultStatus::ok);
	SPI_TRUE(DevicesInUse() == 0);
	SPI_TRUE(!HostInitialized(SPI2_HOST));
	SPI_TRUE(afterRan);
}


// A failed bus free keeps the bus the adapter owns, with the device already removed. A second call frees the bus.
void TestFailedBusFreeKeepsBusOwnership() {
	ResetDriver();
	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	spiMasterModel.failCall = "spi_bus_free";

	SPI_TRUE(spi.Deinitialization() == ResultStatus::error);
	SPI_TRUE(DevicesInUse() == 0);
	SPI_TRUE(HostInitialized(SPI2_HOST));
	SPI_TRUE(spi.State() == IAdapter::PeripheryState::initialized);

	SPI_TRUE(spi.Deinitialization() == ResultStatus::ok);
	SPI_TRUE(!HostInitialized(SPI2_HOST));
	SPI_TRUE(spi.State() == IAdapter::PeripheryState::deinitialized);
}


// The operations that return a status refuse with noInit until the next SetParameters(), which brings them back.
void TestOperationsRefuseThenWorkAgain() {
	ResetDriver();
	SPIProbe spi(SPI2_HOST, 44, 39, 43, 42);
	SetUpAdapter(spi);
	uint8 data[2] = { 0x71, 0x72 };
	SPI_TRUE(spi.Deinitialization() == ResultStatus::ok);

	SPI_TRUE(spi.WriteArray(data, 2) == ResultStatus::noInit);
	SPI_TRUE(spi.BeginWriteBytes(data, 2) == ResultStatus::noInit);
	SPI_TRUE(spi.WaitWriteBytes(0) == ResultStatus::noInit);
	SPI_TRUE(spi.CheckDmaBuffer(data, 2) == ResultStatus::noInit);

	SetUpAdapter(spi);
	SPI_TRUE(spi.State() == IAdapter::PeripheryState::initialized);
	SPI_TRUE(spi.WriteArray(data, 2) == ResultStatus::ok);
}


// A never-initialized adapter's destructor leaves another owner's bus alone. An initialized one frees its own bus.
void TestDestructorReleasesOnlyAnInitializedAdapter() {
	ResetDriver();
	spi_bus_config_t busConfig = {};
	busConfig.max_transfer_sz = 4096;
	SPI_TRUE(spi_bus_initialize(SPI2_HOST, &busConfig, 0) == ESP_OK);
	{
		SPIProbe neverInitialized(SPI2_HOST, 44, 39, 43, 42);
	}
	SPI_TRUE(HostInitialized(SPI2_HOST));

	ResetDriver();
	{
		SPIProbe initialized(SPI2_HOST, 44, 39, 43, 42);
		SetUpAdapter(initialized);
	}
	SPI_TRUE(DevicesInUse() == 0);
	SPI_TRUE(!HostInitialized(SPI2_HOST));
}


}


int main() {
	TestDeinitializationRemovesDeviceAndFreesItsBus();
	TestBusOfAnotherOwnerIsLeft();
	TestOpenWindowIsClosedBeforeDeinitialization();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestFailedDeviceRemovalKeepsDeviceAndState();
	TestFailedBusFreeKeepsBusOwnership();
	TestOperationsRefuseThenWorkAgain();
	TestDestructorReleasesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSPIDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSPIDeinitialization: all checks passed\n");
	return 0;
}
