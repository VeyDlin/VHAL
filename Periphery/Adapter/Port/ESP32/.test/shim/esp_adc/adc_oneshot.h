#pragma once
// Desktop stand-in for ESP-IDF's esp_adc/include/esp_adc/adc_oneshot.h (v5.5.2): the unit and channel types and the oneshot calls
// the ADC adapter makes. The model keeps the unit in use per ADC unit. adc_oneshot_del_unit() returns ESP_ERR_NOT_FOUND for a
// unit that is not in use, as the driver does (esp_adc/adc_oneshot.c). failCall names one call that fails once.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"
#include "soc/soc_caps.h"


// The calibration handle is defined in esp_adc/adc_cali_scheme.h. The oneshot read takes it by pointer only.
struct adc_cali_scheme_t;
typedef adc_cali_scheme_t *adc_cali_handle_t;


typedef enum {
	ADC_UNIT_1 = 0,
	ADC_UNIT_2 = 1,
} adc_unit_t;


typedef enum {
	ADC_CHANNEL_0 = 0,
	ADC_CHANNEL_1 = 1,
	ADC_CHANNEL_2 = 2,
	ADC_CHANNEL_3 = 3,
	ADC_CHANNEL_4 = 4,
	ADC_CHANNEL_5 = 5,
	ADC_CHANNEL_6 = 6,
	ADC_CHANNEL_7 = 7,
} adc_channel_t;


typedef enum {
	ADC_ATTEN_DB_0 = 0,
	ADC_ATTEN_DB_2_5 = 1,
	ADC_ATTEN_DB_6 = 2,
	ADC_ATTEN_DB_12 = 3,
} adc_atten_t;


typedef enum {
	ADC_BITWIDTH_9 = 9,
	ADC_BITWIDTH_10 = 10,
	ADC_BITWIDTH_11 = 11,
	ADC_BITWIDTH_12 = 12,
} adc_bitwidth_t;


typedef enum {
	ADC_ULP_MODE_DISABLE = 0,
	ADC_ULP_MODE_FSM = 1,
} adc_ulp_mode_t;


typedef enum {
	ADC_RTC_CLK_SRC_DEFAULT = 0,
} adc_oneshot_clk_src_t;


typedef struct {
	adc_unit_t unit_id;
	adc_oneshot_clk_src_t clk_src;
	adc_ulp_mode_t ulp_mode;
} adc_oneshot_unit_init_cfg_t;


typedef struct {
	adc_atten_t atten;
	adc_bitwidth_t bitwidth;
} adc_oneshot_chan_cfg_t;


struct adc_oneshot_unit_t {
	adc_unit_t unitId = ADC_UNIT_1;
	adc_ulp_mode_t ulpMode = ADC_ULP_MODE_DISABLE;
};


typedef adc_oneshot_unit_t *adc_oneshot_unit_handle_t;


struct AdcStubRegistry {
	bool unitInUse[2] = { false, false };
	std::vector<std::string> calls;
	const char *failCall = nullptr;
	int rawSample = 1234;
	int voltageSample = 1500;
};


inline AdcStubRegistry adcStubRegistry;


inline bool AdcStubFails(const char *name) {
	if (adcStubRegistry.failCall != nullptr && std::string(adcStubRegistry.failCall) == name) {
		adcStubRegistry.failCall = nullptr;
		return true;
	}

	return false;
}


inline esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *init_config, adc_oneshot_unit_handle_t *ret_unit) {
	adcStubRegistry.calls.push_back("adc_oneshot_new_unit");
	if (AdcStubFails("adc_oneshot_new_unit")) {
		return ESP_FAIL;
	}
	if (adcStubRegistry.unitInUse[init_config->unit_id]) {
		return ESP_ERR_INVALID_STATE;
	}

	adc_oneshot_unit_handle_t handle = new adc_oneshot_unit_t();
	handle->unitId = init_config->unit_id;
	handle->ulpMode = init_config->ulp_mode;
	adcStubRegistry.unitInUse[init_config->unit_id] = true;
	*ret_unit = handle;
	return ESP_OK;
}


inline esp_err_t adc_oneshot_del_unit(adc_oneshot_unit_handle_t handle) {
	adcStubRegistry.calls.push_back("adc_oneshot_del_unit");
	if (AdcStubFails("adc_oneshot_del_unit")) {
		return ESP_FAIL;
	}
	if (handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!adcStubRegistry.unitInUse[handle->unitId]) {
		return ESP_ERR_NOT_FOUND;
	}

	adcStubRegistry.unitInUse[handle->unitId] = false;
	delete handle;
	return ESP_OK;
}


inline esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t handle, adc_channel_t channel, const adc_oneshot_chan_cfg_t *config) {
	(void)channel;
	(void)config;
	if (handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	return ESP_OK;
}


inline esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t handle, adc_channel_t channel, int *out_raw) {
	(void)channel;
	if (handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	*out_raw = adcStubRegistry.rawSample;
	return ESP_OK;
}


inline esp_err_t adc_oneshot_get_calibrated_result(adc_oneshot_unit_handle_t handle, adc_cali_handle_t cali_handle, adc_channel_t channel, int *out_voltage) {
	(void)channel;
	if (handle == nullptr || cali_handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	*out_voltage = adcStubRegistry.voltageSample;
	return ESP_OK;
}
