#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_hs_adv.h (v5.5.2): the advertising-data
// record that the BLE adapter fills in, with the fields it sets. Field names and types match the header.
#include "host/ble_uuid.h"
#include <cstdint>


#define BLE_HS_ADV_F_DISC_GEN 0x02
#define BLE_HS_ADV_F_BREDR_UNSUP 0x04


struct ble_hs_adv_fields {
	uint8_t flags;
	const ble_uuid16_t *uuids16;
	uint8_t num_uuids16;
	unsigned uuids16_is_complete : 1;
	const ble_uuid128_t *uuids128;
	uint8_t num_uuids128;
	unsigned uuids128_is_complete : 1;
	const uint8_t *name;
	uint8_t name_len;
	unsigned name_is_complete : 1;
	const uint8_t *mfg_data;
	uint8_t mfg_data_len;
};
