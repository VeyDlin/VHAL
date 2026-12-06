#pragma once
// Desktop stand-in for ESP-IDF's esp_hw_support/include/esp_random.h (v5.5.2): the random word that the BLE adapter draws for
// a passkey. The stand-in returns a fixed value, so a test can predict the passkey. Each call is logged in espStubCallLog.
#include "esp_stub.h"
#include <cstdint>


inline uint32_t esp_random(void) {
	EspStubLog("esp_random");
	return 0;
}
