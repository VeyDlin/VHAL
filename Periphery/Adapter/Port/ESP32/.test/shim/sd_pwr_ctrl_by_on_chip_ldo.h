#pragma once
// Desktop stand-in for ESP-IDF's components/sdmmc/include/sd_pwr_ctrl_by_on_chip_ldo.h (v5.5.2). sd_pwr_ctrl_new_on_chip_ldo() makes
// the power control driver of the card's IO supply from an on-chip LDO channel, and sd_pwr_ctrl_del_on_chip_ldo() frees it. The model
// counts both calls, so a test can see that the BSP's handle was created once and that no adapter freed it.


#include <cstdint>
#include <esp_err.h>
#include <sd_pwr_ctrl.h>


typedef struct {
	int ldo_chan_id;
} sd_pwr_ctrl_ldo_config_t;


struct sd_pwr_ctrl_drv_t {
	int ldoChannel;
};


struct SdPwrCtrlModel {
	uint32_t created = 0;
	uint32_t deleted = 0;
};


inline SdPwrCtrlModel sdPwrCtrlModel;


inline esp_err_t sd_pwr_ctrl_new_on_chip_ldo(const sd_pwr_ctrl_ldo_config_t *configs, sd_pwr_ctrl_handle_t *ret_drv) {
	if (configs == nullptr || ret_drv == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	sdPwrCtrlModel.created++;
	*ret_drv = new sd_pwr_ctrl_drv_t{configs->ldo_chan_id};
	return ESP_OK;
}


inline esp_err_t sd_pwr_ctrl_del_on_chip_ldo(sd_pwr_ctrl_handle_t ctrl_handle) {
	if (ctrl_handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	sdPwrCtrlModel.deleted++;
	delete ctrl_handle;
	return ESP_OK;
}
