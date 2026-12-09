#pragma once
// Desktop stand-in for ESP-IDF's components/sdmmc/include/sd_pwr_ctrl.h (v5.5.2): the power control handle the SDMMC host carries in
// sdmmc_host_t::pwr_ctrl_handle. The handle is an opaque driver object. The BSP creates it (sd_pwr_ctrl_by_on_chip_ldo.h), and the
// BSP frees it: the SDMMC adapter only passes it on.


struct sd_pwr_ctrl_drv_t;


typedef struct sd_pwr_ctrl_drv_t *sd_pwr_ctrl_handle_t;
