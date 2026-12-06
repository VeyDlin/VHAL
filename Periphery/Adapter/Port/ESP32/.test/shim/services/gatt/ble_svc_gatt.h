#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/services/gatt/include/services/gatt/ble_svc_gatt.h (v5.5.2):
// the GATT service registration that the BLE adapter runs before the host starts. The call is logged in espStubCallLog.
#include "esp_stub.h"


inline void ble_svc_gatt_init(void) {
	EspStubLog("ble_svc_gatt_init");
}
