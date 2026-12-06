#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/services/gap/include/services/gap/ble_svc_gap.h (v5.5.2): the
// GAP service registration that the BLE adapter runs before the host starts. Each call is logged in espStubCallLog.
#include "esp_stub.h"
#include <cstdint>


inline void ble_svc_gap_init(void) {
	EspStubLog("ble_svc_gap_init");
}


inline int ble_svc_gap_device_name_set(const char *name) {
	(void)name;
	EspStubLog("ble_svc_gap_device_name_set");
	return 0;
}


inline int ble_svc_gap_device_appearance_set(uint16_t appearance) {
	(void)appearance;
	EspStubLog("ble_svc_gap_device_appearance_set");
	return 0;
}
