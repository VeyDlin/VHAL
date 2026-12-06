#pragma once
// Desktop stand-in for ESP-IDF's nvs_flash/include/nvs_flash.h (v5.5.2): the one call the Wi-Fi adapter makes at boot.
#include "esp_err.h"


inline esp_err_t nvs_flash_init(void) {
	return ESP_OK;
}
