#pragma once
// Desktop stand-in for the ESP-IDF partition table lookup and the partition read, write and erase. The checks are those of ESP-IDF
// esp_partition/partition_target.c (read-only, offset and size ranges, sector alignment of an erase, the 16-byte alignment of an
// encrypted write as esp_flash_api.c checks it). A write or an erase into an application, bootloader or partition table region aborts,
// as the default ESP-IDF configuration does (esp_flash_api.c:44-48). The partition data lives in the flash model of esp_flash.h.


#include "esp_err.h"
#include "esp_flash.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>


typedef enum {
	ESP_PARTITION_TYPE_APP = 0x00,
	ESP_PARTITION_TYPE_DATA = 0x01,
	ESP_PARTITION_TYPE_BOOTLOADER = 0x02,
	ESP_PARTITION_TYPE_PARTITION_TABLE = 0x03,
	ESP_PARTITION_TYPE_ANY = 0xff
} esp_partition_type_t;


typedef enum : uint8_t {
	ESP_PARTITION_SUBTYPE_DATA_UNDEFINED = 0x06,
	ESP_PARTITION_SUBTYPE_ANY = 0xff
} esp_partition_subtype_t;


typedef struct esp_partition_t {
	esp_flash_t* flash_chip;
	esp_partition_type_t type;
	esp_partition_subtype_t subtype;
	uint32_t address;
	uint32_t size;
	uint32_t erase_size;
	char label[17];
	bool encrypted;
	bool readonly;
} esp_partition_t;


// The partition table of the model. A test adds its entries before it calls Init; the pointers stay valid while the table is not changed.
inline std::vector<esp_partition_t> espPartitionTable;


// Stops the process for a write or an erase into a protected partition, as the ESP-IDF default does (esp_flash_api.c:44-48).
inline void EspPartitionAbortOnProtected(const esp_partition_t* partition) {
	if (partition->type == ESP_PARTITION_TYPE_APP || partition->type == ESP_PARTITION_TYPE_BOOTLOADER ||
		partition->type == ESP_PARTITION_TYPE_PARTITION_TABLE) {
		std::fprintf(stderr, "EspPartition: a write or an erase into a protected partition aborts the device\n");
		std::abort();
	}
}


inline const esp_partition_t* esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype, const char* label) {
	for (const esp_partition_t& entry : espPartitionTable) {
		if (type != ESP_PARTITION_TYPE_ANY && entry.type != type) {
			continue;
		}

		if (subtype != ESP_PARTITION_SUBTYPE_ANY && entry.subtype != subtype) {
			continue;
		}

		if (std::strcmp(entry.label, label) == 0) {
			return &entry;
		}
	}

	return nullptr;
}


inline esp_err_t esp_partition_read(const esp_partition_t* partition, std::size_t src_offset, void* dst, std::size_t size) {
	espFlashModel.readCalls++;

	esp_err_t forced = ESP_OK;
	if (EspFlashTakeForced(forced)) {
		return forced;
	}

	if (src_offset > partition->size) {
		return ESP_ERR_INVALID_ARG;
	}

	if (size > partition->size - src_offset) {
		return ESP_ERR_INVALID_SIZE;
	}

	std::memcpy(dst, espFlashModel.memory.data() + partition->address + src_offset, size);
	return ESP_OK;
}


// A plain program ANDs into the array, as NOR does. An encrypted program needs an address and a size that are multiples of 16.
inline esp_err_t esp_partition_write(const esp_partition_t* partition, std::size_t dst_offset, const void* src, std::size_t size) {
	espFlashModel.programCalls++;

	esp_err_t forced = ESP_OK;
	if (EspFlashTakeForced(forced)) {
		return forced;
	}

	if (partition->readonly) {
		return ESP_ERR_NOT_ALLOWED;
	}

	if (dst_offset > partition->size) {
		return ESP_ERR_INVALID_ARG;
	}

	if (size > partition->size - dst_offset) {
		return ESP_ERR_INVALID_SIZE;
	}

	EspPartitionAbortOnProtected(partition);

	if (partition->encrypted) {
		if (dst_offset % 16 != 0) {
			return ESP_ERR_INVALID_ARG;
		}

		if (size % 16 != 0) {
			return ESP_ERR_INVALID_SIZE;
		}
	}

	uint8_t* target = espFlashModel.memory.data() + partition->address + dst_offset;
	const uint8_t* bytes = static_cast<const uint8_t*>(src);
	for (std::size_t index = 0; index < size; index++) {
		target[index] = static_cast<uint8_t>(target[index] & bytes[index]);
	}

	return ESP_OK;
}


// Erases whole 4 KB sectors of the partition to 0xFF. The offset and the size must be multiples of 4096.
inline esp_err_t esp_partition_erase_range(const esp_partition_t* partition, std::size_t offset, std::size_t size) {
	espFlashModel.eraseCalls++;

	esp_err_t forced = ESP_OK;
	if (EspFlashTakeForced(forced)) {
		return forced;
	}

	if (partition->readonly) {
		return ESP_ERR_NOT_ALLOWED;
	}

	if (offset > partition->size) {
		return ESP_ERR_INVALID_ARG;
	}

	if (size > partition->size - offset) {
		return ESP_ERR_INVALID_SIZE;
	}

	if (size % 4096 != 0) {
		return ESP_ERR_INVALID_SIZE;
	}

	if (offset % 4096 != 0) {
		return ESP_ERR_INVALID_ARG;
	}

	EspPartitionAbortOnProtected(partition);

	std::memset(espFlashModel.memory.data() + partition->address + offset, 0xFF, size);
	return ESP_OK;
}
