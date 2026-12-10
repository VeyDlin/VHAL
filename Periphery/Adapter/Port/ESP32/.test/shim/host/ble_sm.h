#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_sm.h (v5.5.2): the pairing-action record
// and the call that answers a passkey action with the passkey the adapter generated, plus the constants the adapter sets.
#include "esp_stub.h"
#include <cstdint>


#define BLE_SM_PAIR_KEY_DIST_ENC 0x01
#define BLE_SM_PAIR_KEY_DIST_ID 0x02

#define BLE_SM_IO_CAP_DISP_ONLY 0x00
#define BLE_SM_IO_CAP_DISP_YES_NO 0x01
#define BLE_SM_IO_CAP_KEYBOARD_ONLY 0x02
#define BLE_SM_IO_CAP_NO_IO 0x03
#define BLE_SM_IO_CAP_KEYBOARD_DISP 0x04

#define BLE_SM_IOACT_DISP 3


struct ble_sm_io {
	uint8_t action;
	uint32_t passkey;
};


inline int ble_sm_inject_io(uint16_t conn_handle, struct ble_sm_io *pkey) {
	(void)conn_handle;
	(void)pkey;
	EspStubLog("ble_sm_inject_io");
	return 0;
}
