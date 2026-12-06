#pragma once
// Desktop stand-in for ESP-IDF's esp_adc/include/esp_adc/adc_cali_scheme.h (v5.5.2). The host stand-in selects the curve-fitting
// scheme, as the ESP32-S3 does, and not the line-fitting scheme, which the adapter compiles out. The stub counts the live
// calibration handles in adcCaliLiveCount, so a test can see that a release removed every one.
#include <cstdint>

#include "esp_err.h"
#include "esp_adc/adc_oneshot.h"


#define ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED 1
#define ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED 0


typedef struct {
	adc_unit_t unit_id;
	adc_channel_t chan;
	adc_atten_t atten;
	adc_bitwidth_t bitwidth;
} adc_cali_curve_fitting_config_t;


typedef struct {
	adc_unit_t unit_id;
	adc_atten_t atten;
	adc_bitwidth_t bitwidth;
	int default_vref;
} adc_cali_line_fitting_config_t;


struct adc_cali_scheme_t {
	int voltageSample = 1500;
};


inline int adcCaliLiveCount = 0;


inline esp_err_t adc_cali_create_scheme_curve_fitting(const adc_cali_curve_fitting_config_t *config, adc_cali_handle_t *out_handle) {
	(void)config;
	adc_cali_handle_t handle = new adc_cali_scheme_t();
	adcCaliLiveCount++;
	*out_handle = handle;
	return ESP_OK;
}


inline esp_err_t adc_cali_delete_scheme_curve_fitting(adc_cali_handle_t handle) {
	adcStubRegistry.calls.push_back("adc_cali_delete");
	if (handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	adcCaliLiveCount--;
	delete handle;
	return ESP_OK;
}
