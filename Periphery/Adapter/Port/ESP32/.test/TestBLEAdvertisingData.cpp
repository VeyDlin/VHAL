#include <VHAL.h>
#include <esp_bt.h>
#include <esp_random.h>
#include <nvs_flash.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <host/ble_att.h>
#include <host/ble_gap.h>
#include <host/ble_gatt.h>
#include <host/ble_hs.h>
#include <host/ble_hs_adv.h>
#include <host/ble_hs_id.h>
#include <host/ble_hs_mbuf.h>
#include <host/ble_sm.h>
#include <host/ble_store.h>
#include <os/os_mbuf.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include <Adapter/Port/ESP32/Common/BLEAdapterESP.h>
#include <cstdio>
#include <vector>


// Host tests of the raw advertising data of the ESP32 BLE adapter, against the NimBLE stand-ins in shim/. The stand-ins keep the
// bytes that the advertising and scan response calls receive, so the tests compare them byte for byte.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestBLEAdvertisingData.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define BLE_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetStub() {
	espStubCallLog.clear();
	espStubFailCall.clear();
	bleStubControllerUp = false;
	bleStubStopCalled = false;
	bleStubHostTask = nullptr;
	bleStubSyncOnStart = true;
	bleStubAdvertisingData.clear();
	bleStubScanResponseData.clear();
	System::tickLow = 0;
	System::rtosDelayMsHandle = nullptr;
}


// The teardown waits for the host task to leave nimble_port_run(). The wait runs the host task, so the wait really waits.
void InstallExitOnWait() {
	System::rtosDelayMsHandle = [](uint32 delay) -> bool {
		if (!bleStubStopCalled) {
			System::tickLow = System::tickLow + delay;
			return true;
		}

		EspStubLog("wait");
		System::tickLow = System::tickLow + delay;
		if (bleStubHostTask != nullptr) {
			TaskFunction_t task = bleStubHostTask;
			task(nullptr);
		}

		return true;
	};
}


int CountCalls(const std::string& call) {
	int count = 0;
	for (const std::string& entry : espStubCallLog) {
		if (entry == call) {
			count++;
		}
	}

	return count;
}


// Brings the adapter up on the stand-ins, and clears the log of the start.
void SetUpStarted(BLEAdapterESP& ble) {
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.IsStarted());
	espStubCallLog.clear();
}


// Raw advertising data reaches the controller byte for byte. The scan response is sent empty, so no response goes out.
void TestRawAdvertisingReachesTheController() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	SetUpStarted(ble);

	const uint8 advertisement[] = { 0x02, 0x01, 0x06, 0x03, 0x03, 0x0F, 0x18 };
	BLEAdapter::AdvertisingConfig config;
	config.advertisingData = advertisement;

	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::ok);
	BLE_TRUE(bleStubAdvertisingData == std::vector<uint8_t>(advertisement, advertisement + sizeof(advertisement)));
	BLE_TRUE(bleStubScanResponseData.empty());
	BLE_TRUE(CountCalls("ble_gap_adv_set_data") == 1);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_data") == 1);
	BLE_TRUE(CountCalls("ble_gap_adv_set_fields") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_start") == 1);

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// Raw scan response data reaches the controller byte for byte, next to the raw advertisement.
void TestRawScanResponseReachesTheController() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	SetUpStarted(ble);

	const uint8 advertisement[] = { 0x02, 0x01, 0x06 };
	const uint8 scanResponse[] = { 0x04, 0xFF, 0x59, 0x00, 0xAB };
	BLEAdapter::AdvertisingConfig config;
	config.advertisingData = advertisement;
	config.scanResponseData = scanResponse;

	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::ok);
	BLE_TRUE(bleStubAdvertisingData == std::vector<uint8_t>(advertisement, advertisement + sizeof(advertisement)));
	BLE_TRUE(bleStubScanResponseData == std::vector<uint8_t>(scanResponse, scanResponse + sizeof(scanResponse)));
	BLE_TRUE(CountCalls("ble_gap_adv_set_fields") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_fields") == 0);

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// 31 bytes is the legacy limit and is accepted. 32 bytes of either kind is refused with invalidParameter before the controller is
// touched, so no advertisement data is set and advertising does not start.
void TestRawDataOverTheLegacyLimitIsRefused() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	SetUpStarted(ble);

	uint8 full[31] = {};
	uint8 tooLong[32] = {};

	BLEAdapter::AdvertisingConfig config;
	config.advertisingData = tooLong;
	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::invalidParameter);
	BLE_TRUE(CountCalls("ble_gap_adv_set_data") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_start") == 0);

	config.advertisingData = full;
	config.scanResponseData = tooLong;
	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::invalidParameter);
	BLE_TRUE(CountCalls("ble_gap_adv_set_data") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_data") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_start") == 0);

	config.scanResponseData = full;
	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::ok);
	BLE_TRUE(bleStubAdvertisingData.size() == sizeof(full));
	BLE_TRUE(bleStubScanResponseData.size() == sizeof(full));

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// With both spans empty the adapter sends the old field-built data: the name and the flags go through the fields calls, and no raw
// bytes are set.
void TestEmptySpansKeepTheFieldBuiltPath() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	SetUpStarted(ble);

	BLEAdapter::AdvertisingConfig config;
	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::ok);
	BLE_TRUE(CountCalls("ble_gap_adv_set_fields") == 1);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_fields") == 1);
	BLE_TRUE(CountCalls("ble_gap_adv_set_data") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_data") == 0);
	BLE_TRUE(bleStubAdvertisingData.empty());
	BLE_TRUE(bleStubScanResponseData.empty());

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// Raw advertising data makes the other advertising fields no-ops: the name, the service UUIDs and the manufacturer data are not sent.
void TestRawDataIgnoresTheFieldsOfTheConfig() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	SetUpStarted(ble);

	const uint8 advertisement[] = { 0x02, 0x01, 0x06 };
	const BLEAdapter::Uuid serviceUuids[] = { BLEAdapter::Uuid(0x180F) };
	const uint8 manufacturer[] = { 0x59, 0x00 };
	BLEAdapter::AdvertisingConfig config;
	config.advertisingData = advertisement;
	config.includeName = true;
	config.serviceUuids = serviceUuids;
	config.serviceUuidCount = 1;
	config.manufacturerData = manufacturer;
	config.manufacturerDataSize = sizeof(manufacturer);

	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::ok);
	BLE_TRUE(bleStubAdvertisingData == std::vector<uint8_t>(advertisement, advertisement + sizeof(advertisement)));
	BLE_TRUE(CountCalls("ble_gap_adv_set_fields") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_fields") == 0);

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// A raw scan response with a field-built advertisement: the fields go through the fields call, and the raw response replaces the
// field-built one.
void TestRawScanResponseWithFieldBuiltAdvertisement() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	SetUpStarted(ble);

	const uint8 scanResponse[] = { 0x03, 0x09, 0x41, 0x42 };
	BLEAdapter::AdvertisingConfig config;
	config.scanResponseData = scanResponse;

	BLE_TRUE(ble.StartAdvertising(config) == ResultStatus::ok);
	BLE_TRUE(CountCalls("ble_gap_adv_set_fields") == 1);
	BLE_TRUE(CountCalls("ble_gap_adv_set_data") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_fields") == 0);
	BLE_TRUE(CountCalls("ble_gap_adv_rsp_set_data") == 1);
	BLE_TRUE(bleStubScanResponseData == std::vector<uint8_t>(scanResponse, scanResponse + sizeof(scanResponse)));

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


}


int main() {
	TestRawAdvertisingReachesTheController();
	TestRawScanResponseReachesTheController();
	TestRawDataOverTheLegacyLimitIsRefused();
	TestEmptySpansKeepTheFieldBuiltPath();
	TestRawDataIgnoresTheFieldsOfTheConfig();
	TestRawScanResponseWithFieldBuiltAdvertisement();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLEAdvertisingData: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBLEAdvertisingData: all checks passed\n");
	return 0;
}
