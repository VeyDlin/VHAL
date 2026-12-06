#pragma once
// Desktop stand-in for ESP-IDF's esp_adc/include/esp_adc/adc_cali.h (v5.5.2): the raw-to-voltage call the ADC adapter makes.
#include "esp_err.h"
#include "esp_adc/adc_cali_scheme.h"


inline esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t handle, int raw, int *out_voltage) {
	(void)raw;
	if (handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	*out_voltage = handle->voltageSample;
	return ESP_OK;
}
