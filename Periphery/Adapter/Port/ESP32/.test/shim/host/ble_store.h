#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_store.h (v5.5.2): the bond-store status
// callback type, the round-robin status handler that the BLE adapter installs, and the call that drops a peer's bond when it
// pairs again. ble_store_config_init() is declared by no ESP-IDF header; the port declares it, and this stand-in logs its call
// as the store installation of the start.
#include "nimble/ble.h"
#include "esp_stub.h"


struct ble_store_status_event;


typedef int ble_store_status_fn(struct ble_store_status_event *event, void *arg);


inline int ble_store_util_status_rr(struct ble_store_status_event *event, void *arg) {
	(void)event;
	(void)arg;
	return 0;
}


inline int ble_store_util_delete_peer(const ble_addr_t *peer_id_addr) {
	(void)peer_id_addr;
	EspStubLog("ble_store_util_delete_peer");
	return 0;
}


extern "C" {


inline void ble_store_config_init(void) {
	EspStubLog("ble_store_config_init");
}


}
