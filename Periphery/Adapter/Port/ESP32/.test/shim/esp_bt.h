#pragma once
// Desktop stand-in for ESP-IDF's bt/include/esp32/include/esp_bt.h (v5.5.2): the transmit-power call and the power levels that
// the BLE adapter uses. The levels match the header: index 0 is -12 dBm and index 7 is +9 dBm, in 3 dBm steps.
#include "esp_err.h"
#include "esp_stub.h"


typedef enum {
	ESP_BLE_PWR_TYPE_DEFAULT = 11,
} esp_ble_power_type_t;


typedef enum {
	ESP_PWR_LVL_N12 = 0,
	ESP_PWR_LVL_N9 = 1,
	ESP_PWR_LVL_N6 = 2,
	ESP_PWR_LVL_N3 = 3,
	ESP_PWR_LVL_N0 = 4,
	ESP_PWR_LVL_P3 = 5,
	ESP_PWR_LVL_P6 = 6,
	ESP_PWR_LVL_P9 = 7,
} esp_power_level_t;


inline esp_err_t esp_ble_tx_power_set(esp_ble_power_type_t power_type, esp_power_level_t power_level) {
	(void)power_type;
	(void)power_level;
	EspStubLog("esp_ble_tx_power_set");
	return ESP_OK;
}
