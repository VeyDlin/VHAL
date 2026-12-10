#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_hs.h (v5.5.2): the host error codes that the
// BLE adapter maps, the host configuration that it fills in before the host starts, and the callback types of that
// configuration. Values match the header.
#include "host/ble_store.h"
#include "nimble/ble.h"
#include <cstdint>


#define BLE_HS_FOREVER INT32_MAX

#define BLE_HS_EUNKNOWN 17
#define BLE_HS_EALREADY 2
#define BLE_HS_EINVAL 3
#define BLE_HS_EMSGSIZE 4
#define BLE_HS_ENOMEM 6
#define BLE_HS_ENOTCONN 7
#define BLE_HS_EAPP 9
#define BLE_HS_ETIMEOUT 13
#define BLE_HS_EDONE 14
#define BLE_HS_EBUSY 15

// A connection without a handle, as the connect event carries it when the attempt failed.
#define BLE_HS_CONN_HANDLE_NONE 0xFFFF

// An ATT error code is reported as the host error base plus the code.
#define BLE_HS_ERR_ATT_BASE 0x100
#define BLE_HS_ATT_ERR(x) ((x) ? BLE_HS_ERR_ATT_BASE + (x) : 0)


typedef void ble_hs_reset_fn(int reason);
typedef void ble_hs_sync_fn(void);


struct ble_hs_cfg {
	uint8_t sm_io_cap;
	unsigned sm_bonding : 1;
	unsigned sm_mitm : 1;
	unsigned sm_sc : 1;
	uint8_t sm_our_key_dist;
	uint8_t sm_their_key_dist;
	ble_hs_reset_fn *reset_cb;
	ble_hs_sync_fn *sync_cb;
	ble_store_status_fn *store_status_cb;
};


inline struct ble_hs_cfg ble_hs_cfg;
