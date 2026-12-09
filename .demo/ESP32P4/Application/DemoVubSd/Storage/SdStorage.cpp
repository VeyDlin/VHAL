#include <DemoVubSd/Storage/SdStorage.h>
#include <Adapter/Port/ESP32/Common/SDMMCAdapterESP.h>
#include <Drivers/Memory/BlockDevice/BlockDeviceMemory.h>
#include <sd_pwr_ctrl_by_on_chip_ldo.h>
#include <soc/sdmmc_pins.h>
#include <esp_err.h>


namespace DemoVubSd {
	namespace {
		// The on-chip LDO channel that powers the SDMMC IO: LDO_VO4 (sd_pwr_ctrl_by_on_chip_ldo.h, the field's comment). The demo takes no other
		// channel through LDOAdapter, because the power driver holds this one as adjustable.
		constexpr int CardPowerLdoChannel = 4;
		// The card's clock limit of the host, in kHz. 20 MHz is the rate of this demo.
		constexpr uint32 CardFrequencyKhz = 20000;
		// The sector size of an SD card, the block size of the byte view.
		constexpr uint32 CardBlockBytes = 512;


		ASDMMC card;
		BlockDeviceMemory<CardBlockBytes> storage(card);
		sd_pwr_ctrl_handle_t cardPower = nullptr;
		ResultStatus initializationStatus = ResultStatus::notReady;
	}


	ResultStatus InitializeStorage() {
		// The power driver is made once. A second call reuses it, because the LDO channel admits one reference.
		if (cardPower == nullptr) {
			sd_pwr_ctrl_ldo_config_t ldoConfig = { .ldo_chan_id = CardPowerLdoChannel };
			if (sd_pwr_ctrl_new_on_chip_ldo(&ldoConfig, &cardPower) != ESP_OK) {
				cardPower = nullptr;
				initializationStatus = ResultStatus::notReady;
				return initializationStatus;
			}
		}

		// The host's supply is SDMMC_HOST_DEFAULT().io_voltage = 3.3f (components/esp_driver_sdmmc/include/driver/sdmmc_default_configs.h:33),
		// which sdmmc_card_init() sets as 3300 mV through the power handle (components/sdmmc/sdmmc_init.c:55-59).
		// The pins are the slot 0 IOMUX pins of the P4 (components/soc/esp32p4/include/soc/sdmmc_pins.h:9-14).
		ASDMMC::Parameters parameters = {
			.slot = SDMMC_HOST_SLOT_0,
			.busWidth = 4,
			.frequencyKhz = CardFrequencyKhz,
			.pins = {
				.clk = SDMMC_SLOT0_IOMUX_PIN_NUM_CLK,
				.cmd = SDMMC_SLOT0_IOMUX_PIN_NUM_CMD,
				.d0 = SDMMC_SLOT0_IOMUX_PIN_NUM_D0,
				.d1 = SDMMC_SLOT0_IOMUX_PIN_NUM_D1,
				.d2 = SDMMC_SLOT0_IOMUX_PIN_NUM_D2,
				.d3 = SDMMC_SLOT0_IOMUX_PIN_NUM_D3,
			},
			.powerControl = cardPower,
		};

		initializationStatus = card.SetParameters(parameters);
		if (initializationStatus == ResultStatus::ok) {
			initializationStatus = storage.Init();
		}

		return initializationStatus;
	}


	ResultStatus StorageInitializationStatus() {
		return initializationStatus;
	}


	uint32 StorageBlockCount() {
		return card.GetBlockCount();
	}


	BlockDeviceMemory<512>& GetStorage() {
		return storage;
	}
}
