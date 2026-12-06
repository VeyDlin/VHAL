#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_hs_id.h (v5.5.2): the identity-address
// calls that the BLE adapter makes once the host has synced. The public address is the identity the stand-in reports.
#include "nimble/ble.h"
#include "esp_stub.h"
#include <cstdint>


inline int ble_hs_id_infer_auto(int privacy, uint8_t *out_addr_type) {
	(void)privacy;
	EspStubLog("ble_hs_id_infer_auto");
	*out_addr_type = BLE_OWN_ADDR_PUBLIC;
	return 0;
}


inline int ble_hs_id_copy_addr(uint8_t id_addr_type, uint8_t *out_id_addr, int *out_is_nrpa) {
	(void)id_addr_type;
	(void)out_id_addr;
	(void)out_is_nrpa;
	return 0;
}
