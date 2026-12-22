#pragma once
// Desktop stand-in for the ESP-IDF error type and the codes the SPI master model and the ESP32 adapters use. The values match
// the ESP-IDF error table; only the codes that the modelled calls return are defined.


#include <cstdlib>


typedef int esp_err_t;


#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_INVALID_CRC 0x109
#define ESP_ERR_NOT_ALLOWED 0x10D

// The flash layer reports a chip that does not answer as an invalid response (esp_flash_err.h:29).
#define ESP_ERR_FLASH_NO_RESPONSE ESP_ERR_INVALID_RESPONSE

// The ESP-IDF macro aborts on any failure, as the device does.
#define ESP_ERROR_CHECK(error) do { if ((error) != ESP_OK) { std::abort(); } } while (0)
