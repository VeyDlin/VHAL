#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_i2s/include/driver/i2s_pdm.h (v5.5.2). The PDM modes are compiled out of the I2S
// adapter on the host (see soc/soc_caps.h), so only the slot mask that the adapter names is declared here, with the IDF values.
#include "driver/i2s_common.h"


typedef enum {
	I2S_PDM_SLOT_LEFT = 1,
	I2S_PDM_SLOT_RIGHT = 2,
	I2S_PDM_SLOT_BOTH = 3,
} i2s_pdm_slot_mask_t;
