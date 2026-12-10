#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/include/nimble/ble.h (v5.5.2): the address type, the own-address
// types and the one HCI reason the BLE adapter uses. Values match the header.
#include <cstdint>


#define BLE_OWN_ADDR_PUBLIC (0x00)
#define BLE_OWN_ADDR_RANDOM (0x01)

#define BLE_ADDR_PUBLIC (0x00)
#define BLE_ADDR_RANDOM (0x01)
#define BLE_ADDR_PUBLIC_ID (0x02)
#define BLE_ADDR_RANDOM_ID (0x03)


typedef struct ble_addr {
	uint8_t type;
	uint8_t val[6];
} ble_addr_t;


enum {
	BLE_ERR_INV_HCI_CMD_PARMS = 0x12,
	BLE_ERR_REM_USER_CONN_TERM = 0x13,
};
