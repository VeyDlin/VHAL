#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_i2s/include/driver/i2s_tdm.h (v5.5.2). TDM is compiled out of the I2S adapter on the
// host (see soc/soc_caps.h), so the header only has to exist for the include in Platform.h.
#include "driver/i2s_common.h"
