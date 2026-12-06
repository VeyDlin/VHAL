#pragma once
// Desktop stand-in for ESP-IDF's esp_rom_sys.h: the microsecond busy-wait that the I2C bus recovery uses. The host does not wait.
#include <cstdint>


inline void esp_rom_delay_us(uint32_t us) {
	(void)us;
}
