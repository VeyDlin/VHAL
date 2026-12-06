#pragma once
// Desktop stand-in for the ESP-IDF LDO regulator API that LDOAdapterESP.h calls. The names, signatures and config layout follow
// components/esp_hw_support/ldo/include/esp_ldo_regulator.h of ESP-IDF v5.5.2. The shared channel is modelled the way
// esp_ldo_regulator.c keeps it: each channel has a reference count, esp_ldo_acquire_channel() adds one, esp_ldo_release_channel()
// drops one and switches the channel off only when none is left, and it fails with ESP_ERR_INVALID_STATE when the count is
// already zero. An adjustable channel has one user, and only it may change the voltage. A test can make one named call fail once.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"




struct ldo_regulator_channel_t {
	int chan_id;
	int voltage_mv;
	int ref_cnt;
	bool adjustable;
};


typedef struct ldo_regulator_channel_t *esp_ldo_channel_handle_t;


typedef struct {
	int chan_id;
	int voltage_mv;
	struct ldo_extra_flags {
		uint32_t adjustable : 1;
		uint32_t owned_by_hw: 1;
	} flags;
} esp_ldo_channel_config_t;


// Every call the adapter makes, in order. channelState holds one record per channel id, as the driver's s_ldo_channels does.
// enabled is set while a channel has a reference. failCall names one call that fails once.
struct LdoStubRegistry {
	std::vector<std::string> calls;
	const char *failCall = "";
	ldo_regulator_channel_t channelState[4] = {};
	bool enabled[4] = {};
};

inline LdoStubRegistry ldoStubRegistry;


inline bool LdoStubTakeFailure(const char *name) {
	if (ldoStubRegistry.failCall[0] != '\0' && std::string(ldoStubRegistry.failCall) == name) {
		ldoStubRegistry.failCall = "";
		return true;
	}

	return false;
}


inline esp_err_t esp_ldo_acquire_channel(const esp_ldo_channel_config_t *config, esp_ldo_channel_handle_t *out_handle) {
	ldoStubRegistry.calls.push_back("esp_ldo_acquire_channel");
	if (config == nullptr || out_handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (config->chan_id < 0 || config->chan_id >= 4) {
		return ESP_ERR_INVALID_ARG;
	}

	ldo_regulator_channel_t *channel = &ldoStubRegistry.channelState[config->chan_id];
	if (config->flags.adjustable) {
		if (channel->ref_cnt != 0) {
			return ESP_ERR_INVALID_ARG;
		}
	} else if (channel->ref_cnt != 0 && channel->adjustable) {
		return ESP_ERR_INVALID_ARG;
	} else if (channel->ref_cnt != 0 && channel->voltage_mv != config->voltage_mv) {
		return ESP_ERR_INVALID_ARG;
	}

	if (channel->ref_cnt == 0) {
		channel->chan_id = config->chan_id;
		channel->voltage_mv = config->voltage_mv;
		channel->adjustable = config->flags.adjustable != 0;
		ldoStubRegistry.enabled[config->chan_id] = true;
	}
	channel->ref_cnt++;
	*out_handle = channel;
	return ESP_OK;
}


inline esp_err_t esp_ldo_release_channel(esp_ldo_channel_handle_t chan) {
	ldoStubRegistry.calls.push_back("esp_ldo_release_channel");
	if (LdoStubTakeFailure("esp_ldo_release_channel")) {
		return ESP_FAIL;
	}
	if (chan == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (chan->ref_cnt <= 0) {
		return ESP_ERR_INVALID_STATE;
	}

	chan->ref_cnt--;
	if (chan->ref_cnt == 0) {
		ldoStubRegistry.enabled[chan->chan_id] = false;
		chan->voltage_mv = 0;
		chan->adjustable = false;
	}
	return ESP_OK;
}


inline esp_err_t esp_ldo_channel_adjust_voltage(esp_ldo_channel_handle_t chan, int voltage_mv) {
	ldoStubRegistry.calls.push_back("esp_ldo_channel_adjust_voltage");
	if (chan == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!chan->adjustable) {
		return ESP_ERR_NOT_SUPPORTED;
	}

	chan->voltage_mv = voltage_mv;
	return ESP_OK;
}
