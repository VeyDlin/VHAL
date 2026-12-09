#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_sdmmc/include/driver/sdmmc_host.h (v5.5.2): the slot configuration and the host calls
// the SDMMC adapter makes. The host is modelled the way the driver keeps it (esp_driver_sdmmc/src/sdmmc_host.c): sdmmc_host_init()
// is idempotent, sdmmc_host_init_slot() needs the host, and sdmmc_host_deinit_slot() counts the slots and takes the host down with
// the last one (sdmmc_host.c:906-924). The card calls of sdmmc_cmd.h share this record. failCall names one call that fails once.
//
// The card is an array of sectors, in SdmmcModel::blocks. Each read and write is recorded with its buffer, so a test can see the
// buffers the adapter hands to the driver. The model does not reject an unaligned buffer: the driver bounces it (sdmmc_cmd.c:590),
// and the adapter's own rule is checked through the recorded buffers.


#include <driver/gpio.h>
#include <esp_err.h>
#include <sd_protocol_types.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>


typedef struct {
	gpio_num_t clk;
	gpio_num_t cmd;
	gpio_num_t d0;
	gpio_num_t d1;
	gpio_num_t d2;
	gpio_num_t d3;
	gpio_num_t cd;
	gpio_num_t wp;
	uint8_t width;
	uint32_t flags;
} sdmmc_slot_config_t;


// One sector transfer the model ran: the direction, the first sector, the count and the buffer the driver was given.
struct SdmmcModelTransfer {
	bool write = false;
	std::size_t startSector = 0;
	std::size_t sectorCount = 0;
	const void *buffer = nullptr;
};


struct SdmmcModelSlot {
	bool inUse = false;
	sdmmc_slot_config_t config = {};
};


struct SdmmcModel {
	// Every host and card call, in order.
	std::vector<std::string> calls;
	// Names one call that fails once.
	std::string failCall;

	bool hostInitialized = false;
	SdmmcModelSlot slots[2];

	// What sdmmc_card_init() saw in the host descriptor it was given.
	int cardSlot = -1;
	int cardMaxFreqKhz = 0;
	sd_pwr_ctrl_handle_t cardPowerHandle = nullptr;

	// The card. The faults make a call fail until the test clears them: cardAbsent makes the probe time out, the other two make
	// each transfer fail with a data error.
	bool cardAbsent = false;
	bool readFails = false;
	bool writeFails = false;
	int sectorSize = 512;
	std::size_t sectorCount = 128;
	std::vector<uint8_t> blocks;

	// The internal-memory data-cache line the check uses. 64 is the ESP32-P4 (cache_ll.h:931-936, SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE
	// in soc_caps.h:171). 0 is a target whose internal memory has no cache line in esp_cache_get_alignment(), where the check falls
	// back to 4 bytes (esp_driver_sdmmc/src/sdmmc_host.c:1305-1312).
	std::size_t cacheLineBytes = 64;

	// Driver calls whose buffer fails the check. IDF would allocate a DMA heap block for each one (sdmmc_cmd.c:593-623), so the
	// adapter must keep this at zero.
	std::size_t unalignedDriverCalls = 0;

	std::vector<SdmmcModelTransfer> transfers;
};


inline SdmmcModel sdmmcModel;


// Clears every record and makes a card of sectorCount sectors of sectorSize bytes, all zero. A test calls it before it builds an adapter.
inline void ResetSdmmcModel(int sectorSize = 512, std::size_t sectorCount = 128) {
	sdmmcModel = SdmmcModel{};
	sdmmcModel.sectorSize = sectorSize;
	sdmmcModel.sectorCount = sectorCount;
	sdmmcModel.blocks.assign(static_cast<std::size_t>(sectorSize) * sectorCount, 0);
}


// IDF's check (sdmmc_host.c:1287-1316): the buffer and the size are multiples of the line, or of 4 when the line is 0. The
// real function returns ESP_FAIL for a null buffer or an empty span, which converts to true; the model returns false there, and the
// adapter never calls it with an empty span.
inline bool sdmmc_host_check_buffer_alignment(int slot, const void *buf, std::size_t size) {
	(void)slot;
	if (buf == nullptr || size == 0) {
		return false;
	}

	std::size_t alignment = (sdmmcModel.cacheLineBytes != 0) ? sdmmcModel.cacheLineBytes : 4;
	return reinterpret_cast<std::uintptr_t>(buf) % alignment == 0 && size % alignment == 0;
}


// Returns true once for the named call, then clears the failure.
inline bool SdmmcTakeFailure(const char *call) {
	if (!sdmmcModel.failCall.empty() && sdmmcModel.failCall == call) {
		sdmmcModel.failCall.clear();
		return true;
	}

	return false;
}


inline esp_err_t sdmmc_host_init(void) {
	sdmmcModel.calls.push_back("sdmmc_host_init");
	if (SdmmcTakeFailure("sdmmc_host_init")) {
		return ESP_FAIL;
	}

	sdmmcModel.hostInitialized = true;
	return ESP_OK;
}


// A second init of a slot that is in use is refused. The adapter releases its slot before it takes one again.
inline esp_err_t sdmmc_host_init_slot(int slot, const sdmmc_slot_config_t *slotConfig) {
	sdmmcModel.calls.push_back("sdmmc_host_init_slot");
	if (SdmmcTakeFailure("sdmmc_host_init_slot")) {
		return ESP_FAIL;
	}
	if (slot < 0 || slot >= 2 || slotConfig == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!sdmmcModel.hostInitialized) {
		return ESP_ERR_INVALID_STATE;
	}
	if (sdmmcModel.slots[slot].inUse) {
		return ESP_ERR_INVALID_STATE;
	}

	sdmmcModel.slots[slot].inUse = true;
	sdmmcModel.slots[slot].config = *slotConfig;
	return ESP_OK;
}


// Drops one slot. The host goes down with the last slot in use, so a host that another slot still uses stays up.
inline esp_err_t sdmmc_host_deinit_slot(int slot) {
	sdmmcModel.calls.push_back("sdmmc_host_deinit_slot");
	if (SdmmcTakeFailure("sdmmc_host_deinit_slot")) {
		return ESP_FAIL;
	}
	if (slot < 0 || slot >= 2) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!sdmmcModel.hostInitialized || !sdmmcModel.slots[slot].inUse) {
		return ESP_ERR_INVALID_STATE;
	}

	sdmmcModel.slots[slot].inUse = false;
	if (!sdmmcModel.slots[0].inUse && !sdmmcModel.slots[1].inUse) {
		sdmmcModel.hostInitialized = false;
	}

	return ESP_OK;
}
