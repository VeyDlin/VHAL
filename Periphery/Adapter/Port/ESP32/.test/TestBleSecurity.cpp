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
#include <Adapter/Port/ESP32/Common/BleAdapterESP.h>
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
	BleAdapterESP ble;

	BleAdapter::Parameters parameters = { .bonding = true };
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
	BleAdapterESP ble;

	BleAdapter::Parameters bonded = { .bonding = true };
	BLE_TRUE(ble.SetParameters(bonded) == ResultStatus::ok);
	BLE_TRUE(ble_hs_cfg.sm_our_key_dist == bondingKeys);
	BLE_TRUE(ble_hs_cfg.sm_their_key_dist == bondingKeys);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);

	BleAdapter::Parameters unbonded = { .bonding = false };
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
	BleAdapterESP ble;

	BLE_TRUE(ble.SetParameters(BleAdapter::Parameters()) == ResultStatus::ok);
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


// A notification carries the value, so subscribing needs what a read needs. A characteristic without notify and indicate has no such flag.
void TestSubscriptionNeedsTheSecurityOfARead() {
	ResetStub();
	InstallExitOnWait();
	BleAdapterESP ble;
	BleAdapter::Service service(BleAdapter::Uuid(0x180F));
	BleAdapter::CharacteristicStatic<1> open(BleAdapter::Uuid(0x2A19), { .notify = true });
	BleAdapter::CharacteristicStatic<1> encrypted(BleAdapter::Uuid(0x2A1A), { .notify = true });
	BleAdapter::CharacteristicStatic<1> authenticated(BleAdapter::Uuid(0x2A1B), { .indicate = true });
	BleAdapter::CharacteristicStatic<1> readOnly(BleAdapter::Uuid(0x2A1C), { .read = true });
	encrypted.readSecurity = BleAdapter::Security::Encrypted;
	authenticated.readSecurity = BleAdapter::Security::Authenticated;
	readOnly.readSecurity = BleAdapter::Security::Encrypted;
	service.AddCharacteristic(open);
	service.AddCharacteristic(encrypted);
	service.AddCharacteristic(authenticated);
	service.AddCharacteristic(readOnly);
	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BleAdapter::Parameters()) == ResultStatus::ok);

	const ble_gatt_chr_flags both = BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC | BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN;
	BLE_TRUE(bleStubCharacteristics.size() == 4);
	if (bleStubCharacteristics.size() == 4) {
		BLE_TRUE((bleStubCharacteristics[0].flags & both) == 0);
		BLE_TRUE((bleStubCharacteristics[1].flags & BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC) != 0);
		BLE_TRUE((bleStubCharacteristics[2].flags & BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN) != 0);
		BLE_TRUE((bleStubCharacteristics[3].flags & both) == 0);
	}

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// An encryption that fails is PairingFailed and never SecurityChanged, and the level of the link comes from the stack.
void TestFailedPairingAndTheLevelOfTheLink() {
	ResetStub();
	InstallExitOnWait();
	bleStubConnectActive = false;
	BleAdapterESP ble;
	BLE_TRUE(ble.SetParameters(BleAdapter::Parameters()) == ResultStatus::ok);
	std::vector<BleAdapter::Event> events;
	ble.onEvent = [&events](BleAdapter::Event event, BleAdapter::ConnectionHandle /*connection*/) {
		events.push_back(event);
	};

	BLE_TRUE(ble.Connect(BleAdapter::Address(), BleAdapter::ConnectConfig()) == ResultStatus::ok);
	bleStubConnectActive = false;
	ble_gap_event change = {};
	change.type = BLE_GAP_EVENT_ENC_CHANGE;
	change.enc_change.conn_handle = 5;
	change.enc_change.status = BLE_HS_ETIMEOUT;
	bleStubGapCallback(&change, bleStubGapArgument);
	change.enc_change.status = 0;
	bleStubGapCallback(&change, bleStubGapArgument);
	BLE_TRUE(events == std::vector<BleAdapter::Event>({ BleAdapter::Event::PairingFailed, BleAdapter::Event::SecurityChanged }));

	bleStubConnection = {};
	bleStubConnection.conn_handle = 5;
	bleStubConnectionExists = true;
	Result<BleAdapter::Security> open = ble.GetSecurity(5);
	BLE_TRUE(open.IsOk() && open.Value() == BleAdapter::Security::Open);
	bleStubConnection.sec_state.encrypted = 1;
	Result<BleAdapter::Security> encrypted = ble.GetSecurity(5);
	BLE_TRUE(encrypted.IsOk() && encrypted.Value() == BleAdapter::Security::Encrypted);
	bleStubConnection.sec_state.authenticated = 1;
	Result<BleAdapter::Security> authenticated = ble.GetSecurity(5);
	BLE_TRUE(authenticated.IsOk() && authenticated.Value() == BleAdapter::Security::Authenticated);
	Result<BleAdapter::Security> other = ble.GetSecurity(6);
	BLE_TRUE(other.IsErr() && other.Error() == ResultStatus::noConnection);
	bleStubConnectionExists = false;

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


}


int main() {
	TestBondingDistributesEncryptionAndIdentityKeys();
	TestRestartWithoutBondingClearsKeyDistribution();
	TestStoreIsInstalledBeforeHostTask();
	TestSubscriptionNeedsTheSecurityOfARead();
	TestFailedPairingAndTheLevelOfTheLink();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLESecurity: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBLESecurity: all checks passed\n");
	return 0;
}
