#pragma once
#include <Adapter/IAdapter.h>
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <driver/sdmmc_default_configs.h>
#include <driver/sdmmc_host.h>
#include <esp_memory_utils.h>
#include <hal/sdmmc_ll.h>
#include <sd_pwr_ctrl.h>
#include <sdmmc_cmd.h>
#include <soc/sdmmc_pins.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>


using ASdmmc = class SdmmcAdapterESP;


// An SD card on the ESP32 SDMMC host, as an IBlockDevice. It wraps ESP-IDF's sdmmc_host (the slot) and sdmmc_cmd (the card probe and
// the sector transfers). The SD protocol is the driver's: the adapter does not send a command itself.
//
// Geometry: the block size is the card's sector size and the block count is its sector count, both read at SetParameters(). A card
// whose sector size is more than 512 bytes is refused with notSupported.
//
// Presence: the board has no card-detect line, so the card is present from a successful SetParameters() until Deinitialization().
// A card that does not answer its probe returns notExist from SetParameters(). A card removed later shows as an error from the
// next transfer, not as notExist.
//
// Buffers: a span goes to the driver whole, in one transfer, when it lies in internal DMA-capable memory (esp_ptr_dma_capable) and
// IDF's own check accepts it: host.check_buffer_alignment (sdmmc_host.c:1287-1316) requires the address and the size to be multiples
// of the internal-memory data-cache line that esp_cache_get_alignment() reports (esp_mm/esp_cache_msync.c:269-284), or of 4 when that
// line is 0. The ESP32-P4 reports 64 (hal/esp32p4/include/hal/cache_ll.h:931-936). The P4 driver can also DMA PSRAM when it is
// cache-aligned (SOC_SDMMC_PSRAM_DMA_CAPABLE), and this adapter does not use that path. A span that does not meet the rule is moved
// one block at a time through the adapter's own one-block buffer, aligned to maxCacheLineBytes, so the driver never receives a buffer
// that fails the check and never allocates a DMA bounce block of its own (sdmmc_cmd.c:593-623). The adapter does not refuse such a
// span. The one-block buffer is a member, so the adapter object must lie in internal memory, as a global or static in the BSP does.
class SdmmcAdapterESP : public IAdapter, public IBlockDevice {
public:
	// The data and clock pins. A pin left at 0 is not set, and when every pin is unset the driver uses the slot's IOMUX pins. Slot 0
	// of the ESP32-P4 has IOMUX pins only (components/hal/esp32p4/include/hal/sdmmc_ll.h:89); slot 1 routes through the GPIO matrix.
	struct Pins {
		int clk = 0;
		int cmd = 0;
		int d0 = 0;
		int d1 = 0;
		int d2 = 0;
		int d3 = 0;
	};


	struct Parameters {
		// SDMMC_HOST_SLOT_0 or SDMMC_HOST_SLOT_1.
		int slot = SDMMC_HOST_SLOT_0;
		// The data lines in use: 1 or 4.
		uint8 busWidth = 4;
		// The card clock limit of the host, in kHz.
		uint32 frequencyKhz = static_cast<uint32>(SDMMC_FREQ_DEFAULT);
		Pins pins = {};
		// The card's supply, made by the BSP with sd_pwr_ctrl_new_on_chip_ldo(). The adapter passes it to the host and never frees it.
		// nullptr when the card's supply needs no control.
		sd_pwr_ctrl_handle_t powerControl = nullptr;
	};


protected:
	static constexpr uint32 maxBlockBytes = 512U;

	// The largest internal-memory data-cache line of the SDMMC targets. The ESP32-P4 reports 64 (hal/esp32p4/include/hal/cache_ll.h:931-936,
	// SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE in soc/esp32p4/include/soc/soc_caps.h:171). The ESP32 and the ESP32-S3 report no internal line
	// (hal/esp32/cache_hal_esp32.c:61-72, hal/cache_hal.c:321-327), so IDF's check falls back to 4 there, and 64 satisfies that too.
	static constexpr uint32 maxCacheLineBytes = 64U;
	static_assert(maxBlockBytes % maxCacheLineBytes == 0, "a block is a whole number of cache lines");

	Parameters parameters;


private:
	sdmmc_card_t card = {};
	uint32 blockSize = 0;
	uint32 blockCount = 0;
	int heldSlot = SDMMC_HOST_SLOT_0;
	bool slotHeld = false;
	bool cardReady = false;

	// The one-block buffer of the bounce path. It is internal and aligned to the largest line, so IDF's check accepts it on every target.
	alignas(maxCacheLineBytes) uint8 bounceBuffer[maxBlockBytes] = {};


public:
	SdmmcAdapterESP() = default;

	~SdmmcAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Takes the slot, probes the card and reads its geometry. A card that does not answer returns notExist, and the slot is released.
	ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus status = Initialization();
		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	// Releases the slot this adapter took. The IDF host goes down with the last slot in use (sdmmc_host_deinit_slot), so the host is
	// not forced down with sdmmc_host_deinit(), which would stop a slot another adapter holds. The power handle is the BSP's, and it
	// stays allocated. A failed release returns error with the slot kept, and a second call finishes the work.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReleaseSlot();
		if (status != ResultStatus::ok) {
			return status;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	uint32 GetBlockSize() const override {
		return blockSize;
	}


	uint32 GetBlockCount() const override {
		return blockCount;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckInitialized();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!cardReady) {
			return ResultStatus::notExist;
		}

		uint32 count = static_cast<uint32>(data.size() / blockSize);
		if (count == 0) {
			return ResultStatus::ok;
		}

		if (IsWholeSpan(data.data(), data.size())) {
			return ToResult(sdmmc_read_sectors(&card, data.data(), firstBlock, count), ResultStatus::readError);
		}

		for (uint32 i = 0; i < count; i++) {
			ResultStatus blockStatus = ToResult(sdmmc_read_sectors(&card, bounceBuffer, firstBlock + i, 1), ResultStatus::readError);
			if (blockStatus != ResultStatus::ok) {
				return blockStatus;
			}

			std::memcpy(data.data() + static_cast<std::size_t>(i) * blockSize, bounceBuffer, blockSize);
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		ResultStatus status = CheckInitialized();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!cardReady) {
			return ResultStatus::notExist;
		}

		uint32 count = static_cast<uint32>(data.size() / blockSize);
		if (count == 0) {
			return ResultStatus::ok;
		}

		if (IsWholeSpan(data.data(), data.size())) {
			return ToResult(sdmmc_write_sectors(&card, data.data(), firstBlock, count), ResultStatus::writeError);
		}

		for (uint32 i = 0; i < count; i++) {
			std::memcpy(bounceBuffer, data.data() + static_cast<std::size_t>(i) * blockSize, blockSize);
			ResultStatus blockStatus = ToResult(sdmmc_write_sectors(&card, bounceBuffer, firstBlock + i, 1), ResultStatus::writeError);
			if (blockStatus != ResultStatus::ok) {
				return blockStatus;
			}
		}

		return ResultStatus::ok;
	}


	// The adapter keeps no write cache: each write is complete when the driver returns it. Returns notExist when the card is gone.
	ResultStatus Sync() override {
		ResultStatus status = CheckInitialized();
		if (status != ResultStatus::ok) {
			return status;
		}

		return cardReady ? ResultStatus::ok : ResultStatus::notExist;
	}


	// The board has no write-protect line, so the card is never reported read-only.
	ResultStatus IsReadOnly() override {
		return CheckInitialized();
	}


	ResultStatus IsPresent() override {
		ResultStatus status = CheckInitialized();
		if (status != ResultStatus::ok) {
			return status;
		}

		return cardReady ? ResultStatus::ok : ResultStatus::notExist;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (parameters.busWidth != 1 && parameters.busWidth != 4) {
			return ResultStatus::invalidParameter;
		}

		if (!PinsFitSlot()) {
			return ResultStatus::invalidParameter;
		}

		status = ReleaseSlot();
		if (status != ResultStatus::ok) {
			return status;
		}

		esp_err_t error = sdmmc_host_init();
		if (error != ESP_OK) {
			return ToResult(error, ResultStatus::error);
		}

		sdmmc_slot_config_t slotConfig = {};
		slotConfig.clk = static_cast<gpio_num_t>(parameters.pins.clk);
		slotConfig.cmd = static_cast<gpio_num_t>(parameters.pins.cmd);
		slotConfig.d0 = static_cast<gpio_num_t>(parameters.pins.d0);
		slotConfig.d1 = static_cast<gpio_num_t>(parameters.pins.d1);
		slotConfig.d2 = static_cast<gpio_num_t>(parameters.pins.d2);
		slotConfig.d3 = static_cast<gpio_num_t>(parameters.pins.d3);
		slotConfig.cd = SDMMC_SLOT_NO_CD;
		slotConfig.wp = SDMMC_SLOT_NO_WP;
		slotConfig.width = parameters.busWidth;
		slotConfig.flags = 0;

		error = sdmmc_host_init_slot(parameters.slot, &slotConfig);
		if (error != ESP_OK) {
			return ToResult(error, ResultStatus::error);
		}

		heldSlot = parameters.slot;
		slotHeld = true;

		sdmmc_host_t host = SDMMC_HOST_DEFAULT();
		host.slot = parameters.slot;
		host.max_freq_khz = static_cast<int>(parameters.frequencyKhz);
		host.pwr_ctrl_handle = parameters.powerControl;

		error = sdmmc_card_init(&host, &card);
		if (error != ESP_OK) {
			// A failed release keeps the slot marked as held, and the next Initialization() releases it first.
			ReleaseSlot();
			if (error == ESP_ERR_TIMEOUT) {
				return ResultStatus::notExist;
			}

			return ToResult(error, ResultStatus::error);
		}

		if (card.csd.sector_size <= 0 || static_cast<uint32>(card.csd.sector_size) > maxBlockBytes) {
			ReleaseSlot();
			return ResultStatus::notSupported;
		}

		if (card.csd.capacity <= 0) {
			ReleaseSlot();
			return ResultStatus::invalidData;
		}

		blockSize = static_cast<uint32>(card.csd.sector_size);
		blockCount = static_cast<uint32>(card.csd.capacity);
		cardReady = true;
		return AfterInitialization();
	}


private:
	ResultStatus CheckInitialized() const {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::ok;
	}


	// Drops the slot this adapter holds, and the card with it. The card stays marked ready until the release succeeds.
	ResultStatus ReleaseSlot() {
		if (slotHeld) {
			if (sdmmc_host_deinit_slot(heldSlot) != ESP_OK) {
				return ResultStatus::error;
			}

			slotHeld = false;
		}

		cardReady = false;
		return ResultStatus::ok;
	}


	// A span goes to the driver whole when it lies in internal memory from its first byte to its last, and IDF's own check for the
	// card's host accepts it. The check is the one sdmmc_read_sectors() makes (sdmmc_cmd.c:593), so the driver never bounces the span.
	bool IsWholeSpan(const void *buffer, std::size_t size) const {
		const uint8 *first = static_cast<const uint8 *>(buffer);
		const uint8 *last = first + size - 1;
		return esp_ptr_dma_capable(first) && esp_ptr_dma_capable(last)
			&& card.host.check_buffer_alignment(card.host.slot, first, size);
	}


	// Slot 0 has no GPIO matrix on the P4 (sdmmc_ll.h:89), so the driver routes only its IOMUX pins there. An unset pin means the IOMUX
	// pin. When any pin is set, the lines the bus width uses must all name their IOMUX pins: the driver switches to the matrix on any
	// other pin (sdmmc_host.c:673-692), and that route does not exist on slot 0. Slot 1, and a target whose slot 0 has a matrix, accept
	// any pin.
	bool PinsFitSlot() const {
#if !SDMMC_LL_SLOT_SUPPORT_GPIO_MATRIX(0)
		if (parameters.slot != SDMMC_HOST_SLOT_0) {
			return true;
		}

		bool anySet = parameters.pins.clk != 0 || parameters.pins.cmd != 0 || parameters.pins.d0 != 0
			|| parameters.pins.d1 != 0 || parameters.pins.d2 != 0 || parameters.pins.d3 != 0;
		if (!anySet) {
			return true;
		}

		bool fits = parameters.pins.clk == SDMMC_SLOT0_IOMUX_PIN_NUM_CLK
			&& parameters.pins.cmd == SDMMC_SLOT0_IOMUX_PIN_NUM_CMD
			&& parameters.pins.d0 == SDMMC_SLOT0_IOMUX_PIN_NUM_D0;
		if (parameters.busWidth == 4) {
			fits = fits && parameters.pins.d1 == SDMMC_SLOT0_IOMUX_PIN_NUM_D1
				&& parameters.pins.d2 == SDMMC_SLOT0_IOMUX_PIN_NUM_D2
				&& parameters.pins.d3 == SDMMC_SLOT0_IOMUX_PIN_NUM_D3;
		}

		return fits;
#else
		return true;
#endif
	}


	// Maps an ESP-IDF status. dataError is the status of a CRC failure in a transfer: readError for a read, writeError for a write.
	static ResultStatus ToResult(esp_err_t error, ResultStatus dataError) {
		if (error == ESP_OK) {
			return ResultStatus::ok;
		}

		if (error == ESP_ERR_TIMEOUT) {
			return ResultStatus::timeout;
		}

		if (error == ESP_ERR_INVALID_CRC) {
			return dataError;
		}

		if (error == ESP_ERR_INVALID_ARG || error == ESP_ERR_INVALID_SIZE) {
			return ResultStatus::invalidParameter;
		}

		if (error == ESP_ERR_INVALID_STATE) {
			return ResultStatus::noInit;
		}

		if (error == ESP_ERR_NOT_SUPPORTED) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::error;
	}
};
