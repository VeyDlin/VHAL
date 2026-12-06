#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_uuid.h (v5.5.2): the 16-bit and 128-bit
// UUID records and their union, as the BLE adapter stores them in the NimBLE tables.
#include <cstdint>


enum {
	BLE_UUID_TYPE_16 = 16,
	BLE_UUID_TYPE_128 = 128,
};


typedef struct ble_uuid {
	uint8_t type;
} ble_uuid_t;


typedef struct ble_uuid16 {
	ble_uuid_t u;
	uint16_t value;
} ble_uuid16_t;


typedef struct ble_uuid128 {
	ble_uuid_t u;
	uint8_t value[16];
} ble_uuid128_t;


typedef union ble_uuid_any {
	ble_uuid_t u;
	ble_uuid16_t u16;
	ble_uuid128_t u128;
} ble_uuid_any_t;
