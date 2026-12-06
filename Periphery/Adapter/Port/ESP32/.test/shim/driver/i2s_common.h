#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_i2s/include/driver/i2s_common.h (v5.5.2): the port and role types, the channel config
// and its default macro, and the channel calls the I2S adapter makes. The model keeps the channels created by i2s_new_channel(),
// each with its enabled state. Like the driver, enabling an enabled channel and disabling a disabled one return
// ESP_ERR_INVALID_STATE, and i2s_del_channel() refuses a channel that is still enabled (esp_driver_i2s/i2s_common.c). failCall
// names one call that fails once.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "driver/gpio.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"


typedef enum {
	I2S_NUM_0 = 0,
	I2S_NUM_1 = 1,
	I2S_NUM_AUTO = 2,
} i2s_port_t;


typedef enum {
	I2S_ROLE_MASTER = 0,
	I2S_ROLE_SLAVE = 1,
} i2s_role_t;


typedef enum {
	I2S_CLK_SRC_DEFAULT = 0,
} i2s_clock_src_t;


typedef struct {
	i2s_port_t id;
	i2s_role_t role;
	uint32_t dma_desc_num;
	uint32_t dma_frame_num;
	bool auto_clear_after_cb;
	bool auto_clear_before_cb;
	bool auto_clear;
} i2s_chan_config_t;


// The argument order follows the IDF macro: port, role, then the default descriptor and frame counts.
#define I2S_CHANNEL_DEFAULT_CONFIG(port_id, role) { (port_id), (role), 6, 240, false, false, false }


#define I2S_GPIO_UNUSED ((gpio_num_t)-1)


struct i2s_channel_obj_t {
	bool inUse = false;
	bool enabled = false;
	bool isTx = false;
	i2s_port_t port = I2S_NUM_0;
};


typedef i2s_channel_obj_t *i2s_chan_handle_t;


struct I2sStubRegistry {
	std::array<i2s_channel_obj_t, 4> channels = {};
	std::vector<std::string> calls;
	const char *failCall = nullptr;
};


inline I2sStubRegistry i2sStubRegistry;


inline bool I2sStubFails(const char *name) {
	if (i2sStubRegistry.failCall != nullptr && std::string(i2sStubRegistry.failCall) == name) {
		i2sStubRegistry.failCall = nullptr;
		return true;
	}

	return false;
}


inline esp_err_t i2s_new_channel(const i2s_chan_config_t *chan_cfg, i2s_chan_handle_t *ret_tx_handle, i2s_chan_handle_t *ret_rx_handle) {
	i2sStubRegistry.calls.push_back("i2s_new_channel");
	if (I2sStubFails("i2s_new_channel")) {
		return ESP_FAIL;
	}
	int needed = (ret_tx_handle != nullptr ? 1 : 0) + (ret_rx_handle != nullptr ? 1 : 0);
	int freeCount = 0;
	for (const i2s_channel_obj_t &channel : i2sStubRegistry.channels) {
		if (!channel.inUse) {
			freeCount++;
		}
	}
	if (freeCount < needed) {
		return ESP_ERR_NO_MEM;
	}

	i2s_chan_handle_t *outputs[2] = { ret_tx_handle, ret_rx_handle };
	bool isTx[2] = { true, false };
	for (int output = 0; output < 2; output++) {
		if (outputs[output] == nullptr) {
			continue;
		}
		for (i2s_channel_obj_t &channel : i2sStubRegistry.channels) {
			if (!channel.inUse) {
				channel.inUse = true;
				channel.enabled = false;
				channel.isTx = isTx[output];
				channel.port = chan_cfg->id;
				*outputs[output] = &channel;
				break;
			}
		}
	}
	return ESP_OK;
}


inline esp_err_t i2s_channel_enable(i2s_chan_handle_t handle) {
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	if (handle->enabled) {
		return ESP_ERR_INVALID_STATE;
	}
	handle->enabled = true;
	return ESP_OK;
}


inline esp_err_t i2s_channel_disable(i2s_chan_handle_t handle) {
	i2sStubRegistry.calls.push_back(handle != nullptr && handle->isTx ? "i2s_channel_disable:tx" : "i2s_channel_disable:rx");
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!handle->enabled) {
		return ESP_ERR_INVALID_STATE;
	}
	handle->enabled = false;
	return ESP_OK;
}


inline esp_err_t i2s_del_channel(i2s_chan_handle_t handle) {
	i2sStubRegistry.calls.push_back(handle != nullptr && handle->isTx ? "i2s_del_channel:tx" : "i2s_del_channel:rx");
	if (I2sStubFails("i2s_del_channel")) {
		return ESP_FAIL;
	}
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	if (handle->enabled) {
		return ESP_ERR_INVALID_STATE;
	}
	handle->inUse = false;
	return ESP_OK;
}


inline esp_err_t i2s_channel_read(i2s_chan_handle_t handle, void *buffer, size_t buffer_size, size_t *bytes_read, uint32_t timeout_ms) {
	(void)buffer;
	(void)timeout_ms;
	if (handle == nullptr || !handle->enabled) {
		return ESP_ERR_INVALID_STATE;
	}
	*bytes_read = buffer_size;
	return ESP_OK;
}


inline esp_err_t i2s_channel_write(i2s_chan_handle_t handle, const void *buffer, size_t buffer_size, size_t *bytes_written, uint32_t timeout_ms) {
	(void)buffer;
	(void)timeout_ms;
	if (handle == nullptr || !handle->enabled) {
		return ESP_ERR_INVALID_STATE;
	}
	*bytes_written = buffer_size;
	return ESP_OK;
}
