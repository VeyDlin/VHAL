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
#include <string>
#include <vector>

// Host tests of the security set-up of the ESP32 BLE start, against the NimBLE and controller stand-ins in shim/. The start
// installs NimBLE's bond store before the host task exists, and it distributes the encryption and identity keys in both
// directions with bonding. Without bonding both distributions are cleared, so a restart does not keep the last run's keys.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestBLESecurity.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define BLE_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


const uint8_t bondingKeys = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;


void ResetStub() {
	espStubCallLog.clear();
	espStubFailCall.clear();
	bleStubControllerUp = false;
	bleStubStopCalled = false;
	bleStubHostTask = nullptr;
	bleStubSyncOnStart = true;
	System::tickLow = 0;
	System::rtosDelayMsHandle = nullptr;
}


// Each wait advances the clock by the delay. After nimble_port_stop() the wait runs the host task, which leaves nimble_port_run().
void InstallExitOnWait() {
	System::rtosDelayMsHandle = [](uint32 delay) -> bool {
		System::tickLow = System::tickLow + delay;
		if (bleStubStopCalled && bleStubHostTask != nullptr) {
			TaskFunction_t task = bleStubHostTask;
			task(nullptr);
		}

		return true;
	};
}


// The position of the first entry of the log that equals call, or -1 when the call was not logged.
int IndexOfCall(const std::string& call) {
	for (std::size_t i = 0; i < espStubCallLog.size(); i++) {
		if (espStubCallLog[i] == call) {
			return static_cast<int>(i);
		}
	}

	return -1;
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


// With bonding, the start gives both sides the encryption and identity keys.
void TestBondingDistributesEncryptionAndIdentityKeys() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLEAdapter::Parameters parameters = { .bonding = true };
	BLE_TRUE(ble.SetParameters(parameters) == ResultStatus::ok);
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(ble_hs_cfg.sm_our_key_dist == bondingKeys);
	BLE_TRUE(ble_hs_cfg.sm_their_key_dist == bondingKeys);

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// A restart without bonding clears both distributions, although the last start had given them. The values are assigned, so
// the keys of the earlier run are not kept.
void TestRestartWithoutBondingClearsKeyDistribution() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLEAdapter::Parameters bonded = { .bonding = true };
	BLE_TRUE(ble.SetParameters(bonded) == ResultStatus::ok);
	BLE_TRUE(ble_hs_cfg.sm_our_key_dist == bondingKeys);
	BLE_TRUE(ble_hs_cfg.sm_their_key_dist == bondingKeys);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);

	BLEAdapter::Parameters unbonded = { .bonding = false };
	BLE_TRUE(ble.SetParameters(unbonded) == ResultStatus::ok);
	BLE_TRUE(ble.IsStarted());
	BLE_TRUE(ble_hs_cfg.sm_our_key_dist == 0);
	BLE_TRUE(ble_hs_cfg.sm_their_key_dist == 0);

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// The bond store is installed once per start, after the NimBLE port is initialised and before the host task exists.
void TestStoreIsInstalledBeforeHostTask() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(CountCalls("ble_store_config_init") == 1);

	int storeIndex = IndexOfCall("ble_store_config_init");
	int portInitIndex = IndexOfCall("nimble_port_init");
	int hostTaskIndex = IndexOfCall("nimble_port_freertos_init");

	BLE_TRUE(portInitIndex >= 0);
	BLE_TRUE(hostTaskIndex >= 0);
	BLE_TRUE(storeIndex > portInitIndex);
	BLE_TRUE(storeIndex < hostTaskIndex);

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


}


int main() {
	TestBondingDistributesEncryptionAndIdentityKeys();
	TestRestartWithoutBondingClearsKeyDistribution();
	TestStoreIsInstalledBeforeHostTask();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLESecurity: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBLESecurity: all checks passed\n");
	return 0;
}
