#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_dac/include/driver/dac_oneshot.h (v5.5.2): the handle, the config, and the three
// oneshot calls the DAC adapter makes. The model keeps one owner per DAC channel. dac_oneshot_del_channel() returns an error and
// keeps the handle when it fails, as the driver does: the driver returns before it frees the handle (esp_driver_dac/dac_oneshot.c).
// failCall names one call that fails once.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"


typedef enum {
	DAC_CHAN_0 = 0,
	DAC_CHAN_1 = 1,
} dac_channel_t;


typedef struct {
	dac_channel_t chan_id;
} dac_oneshot_config_t;


struct dac_oneshot_s {
	dac_channel_t chanId = DAC_CHAN_0;
	uint8_t value = 0;
};


typedef dac_oneshot_s *dac_oneshot_handle_t;


struct DacStubRegistry {
	bool channelInUse[2] = { false, false };
	const char *failCall = nullptr;
	std::vector<std::string> calls;
};


inline DacStubRegistry dacStubRegistry;


// Logs the call, then reports whether failCall names it. failCall applies once.
inline bool DacStubFails(const char *name) {
	dacStubRegistry.calls.push_back(name);
	if (dacStubRegistry.failCall != nullptr && std::string(dacStubRegistry.failCall) == name) {
		dacStubRegistry.failCall = nullptr;
		return true;
	}

	return false;
}


inline esp_err_t dac_oneshot_new_channel(const dac_oneshot_config_t *oneshot_cfg, dac_oneshot_handle_t *ret_handle) {
	if (DacStubFails("dac_oneshot_new_channel")) {
		return ESP_FAIL;
	}
	if (dacStubRegistry.channelInUse[oneshot_cfg->chan_id]) {
		return ESP_ERR_INVALID_STATE;
	}

	dac_oneshot_handle_t handle = new dac_oneshot_s();
	handle->chanId = oneshot_cfg->chan_id;
	dacStubRegistry.channelInUse[oneshot_cfg->chan_id] = true;
	*ret_handle = handle;
	return ESP_OK;
}


inline esp_err_t dac_oneshot_del_channel(dac_oneshot_handle_t handle) {
	if (DacStubFails("dac_oneshot_del_channel")) {
		return ESP_FAIL;
	}
	if (handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!dacStubRegistry.channelInUse[handle->chanId]) {
		return ESP_ERR_INVALID_STATE;
	}

	dacStubRegistry.channelInUse[handle->chanId] = false;
	delete handle;
	return ESP_OK;
}


inline esp_err_t dac_oneshot_output_voltage(dac_oneshot_handle_t handle, uint8_t digi_value) {
	if (handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	handle->value = digi_value;
	return ESP_OK;
}
