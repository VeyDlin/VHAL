#pragma once
// Desktop stand-in for the ESP-IDF flash chip: one chip with a RAM array, erased to 0xFF, that the partition shim (esp_partition.h)
// programs with AND and erases to 0xFF. esp_flash_read_id returns the ID the test sets. The forced result makes the next model call
// return a chosen ESP-IDF error without touching the array, so a test can check the status mapping of each error.


#include "esp_err.h"

#include <cstddef>
#include <cstdint>
#include <vector>


struct esp_flash_t {
	uint32_t id = 0;
};


struct EspFlashModel {
	std::vector<uint8_t> memory;
	uint32_t readId = 0;
	bool forceNext = false;
	esp_err_t forcedError = ESP_OK;
	uint32_t readCalls = 0;
	uint32_t programCalls = 0;
	uint32_t eraseCalls = 0;
	uint32_t readIdCalls = 0;


	void Reset(std::size_t bytes) {
		memory.assign(bytes, 0xFF);
		readId = 0;
		forceNext = false;
		forcedError = ESP_OK;
		readCalls = 0;
		programCalls = 0;
		eraseCalls = 0;
		readIdCalls = 0;
	}
};


inline EspFlashModel espFlashModel;
inline esp_flash_t espFlashDefaultChip {};
inline esp_flash_t* esp_flash_default_chip = &espFlashDefaultChip;


// Takes the forced result of the next model call, when one is set. Returns true and the error when it was taken.
inline bool EspFlashTakeForced(esp_err_t& error) {
	if (!espFlashModel.forceNext) {
		return false;
	}

	espFlashModel.forceNext = false;
	error = espFlashModel.forcedError;
	return true;
}


// Reads the 24-bit ID of the chip. The result is the value the test set (manufacturer in bits 23:16, memory type in 15:8, capacity
// code in 7:0), or the error the test forced.
inline esp_err_t esp_flash_read_id(esp_flash_t* chip, uint32_t* out_id) {
	espFlashModel.readIdCalls++;

	esp_err_t forced = ESP_OK;
	if (EspFlashTakeForced(forced)) {
		return forced;
	}

	if (chip == nullptr || out_id == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	*out_id = espFlashModel.readId;
	return ESP_OK;
}
