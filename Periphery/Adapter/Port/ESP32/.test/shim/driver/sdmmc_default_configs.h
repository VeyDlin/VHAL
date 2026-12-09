#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_sdmmc/include/driver/sdmmc_default_configs.h (v5.5.2): the slot numbers, the
// no-card-detect and no-write-protect markers, and SDMMC_HOST_DEFAULT(). The macro keeps the IDF field order of the host
// descriptor for the fields the model has; the function pointers of the IDF macro are not modelled, because the model's calls
// are free functions.


#include <sd_protocol_types.h>


#define SDMMC_HOST_SLOT_0 0
#define SDMMC_HOST_SLOT_1 1

// GPIO_NUM_NC of the IDF: no card detect and no write protect line.
#define SDMMC_SLOT_NO_CD (-1)
#define SDMMC_SLOT_NO_WP (-1)


#define SDMMC_HOST_DEFAULT() {\
    .flags = SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_DDR | SDMMC_HOST_FLAG_DEINIT_ARG, \
    .slot = SDMMC_HOST_SLOT_1, \
    .max_freq_khz = SDMMC_FREQ_DEFAULT, \
    .io_voltage = 3.3f, \
    .pwr_ctrl_handle = nullptr, \
    .check_buffer_alignment = &sdmmc_host_check_buffer_alignment, \
}
