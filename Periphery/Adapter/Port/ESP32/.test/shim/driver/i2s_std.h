#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_i2s/include/driver/i2s_std.h (v5.5.2): the clock, slot and GPIO configs of the standard
// mode, with the default macros the I2S adapter uses. The field names and types follow the IDF header. The slot macros are
// brace lists, as in the IDF header, so the adapter can assign them and then set the fields it changes.
#include <cstdint>

#include "driver/i2s_common.h"


typedef enum {
	I2S_MCLK_MULTIPLE_128 = 128,
	I2S_MCLK_MULTIPLE_256 = 256,
	I2S_MCLK_MULTIPLE_384 = 384,
	I2S_MCLK_MULTIPLE_512 = 512,
} i2s_mclk_multiple_t;


typedef enum {
	I2S_DATA_BIT_WIDTH_16BIT = 16,
	I2S_DATA_BIT_WIDTH_24BIT = 24,
	I2S_DATA_BIT_WIDTH_32BIT = 32,
} i2s_data_bit_width_t;


typedef enum {
	I2S_SLOT_BIT_WIDTH_AUTO = 0,
	I2S_SLOT_BIT_WIDTH_16BIT = 16,
	I2S_SLOT_BIT_WIDTH_24BIT = 24,
	I2S_SLOT_BIT_WIDTH_32BIT = 32,
} i2s_slot_bit_width_t;


typedef enum {
	I2S_SLOT_MODE_MONO = 1,
	I2S_SLOT_MODE_STEREO = 2,
} i2s_slot_mode_t;


typedef enum {
	I2S_STD_SLOT_LEFT = 1,
	I2S_STD_SLOT_RIGHT = 2,
	I2S_STD_SLOT_BOTH = 3,
} i2s_std_slot_mask_t;


typedef struct {
	uint32_t sample_rate_hz;
	i2s_clock_src_t clk_src;
	i2s_mclk_multiple_t mclk_multiple;
} i2s_std_clk_config_t;


typedef struct {
	i2s_data_bit_width_t data_bit_width;
	i2s_slot_bit_width_t slot_bit_width;
	i2s_slot_mode_t slot_mode;
	i2s_std_slot_mask_t slot_mask;
	uint32_t ws_width;
	bool ws_pol;
	bool bit_shift;
	bool left_align;
	bool big_endian;
	bool bit_order_lsb;
} i2s_std_slot_config_t;


typedef struct {
	gpio_num_t mclk;
	gpio_num_t bclk;
	gpio_num_t ws;
	gpio_num_t dout;
	gpio_num_t din;
	struct {
		bool mclk_inv;
		bool bclk_inv;
		bool ws_inv;
	} invert_flags;
} i2s_std_gpio_config_t;


typedef struct {
	i2s_std_clk_config_t clk_cfg;
	i2s_std_slot_config_t slot_cfg;
	i2s_std_gpio_config_t gpio_cfg;
} i2s_std_config_t;


// Accepts the configuration of a channel that i2s_new_channel() created. The model keeps no clock or slot state.
inline esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t handle, const i2s_std_config_t *std_cfg) {
	(void)std_cfg;
	i2sStubRegistry.calls.push_back("i2s_channel_init_std_mode");
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	return ESP_OK;
}


#define I2S_STD_CLK_DEFAULT_CONFIG(sample_rate) { (sample_rate), I2S_CLK_SRC_DEFAULT, I2S_MCLK_MULTIPLE_256 }


#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits_per_sample, mode) \
	{ (bits_per_sample), I2S_SLOT_BIT_WIDTH_AUTO, (mode), I2S_STD_SLOT_BOTH, (bits_per_sample), false, true, false, false, false }


#define I2S_STD_MSB_SLOT_DEFAULT_CONFIG(bits_per_sample, mode) \
	{ (bits_per_sample), I2S_SLOT_BIT_WIDTH_AUTO, (mode), I2S_STD_SLOT_BOTH, (bits_per_sample), false, false, false, false, false }


#define I2S_STD_PCM_SLOT_DEFAULT_CONFIG(bits_per_sample, mode) \
	{ (bits_per_sample), I2S_SLOT_BIT_WIDTH_AUTO, (mode), I2S_STD_SLOT_BOTH, 1, true, true, false, false, false }
