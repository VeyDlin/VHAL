#pragma once
// Desktop stand-in for the ESP-IDF RMT encoder API (driver/rmt_encoder.h, ESP-IDF v5.5.2) that RmtAdapterESP.h calls: the bytes
// encoder config (rmt_encoder.h:124-130), the copy encoder config (rmt_encoder.h:135), and their factories and delete. The encode
// functions are not modelled: a test reads what the adapter configured, from the registry in rmt_common.h.
#include "driver/rmt_common.h"


// One bit of the byte stream becomes one symbol: bit0 for a 0 bit and bit1 for a 1 bit, MSB first when msb_first is set.
typedef struct {
	rmt_symbol_word_t bit0;
	rmt_symbol_word_t bit1;
	struct {
		uint32_t msb_first : 1;
	} flags;
} rmt_bytes_encoder_config_t;


typedef struct {
} rmt_copy_encoder_config_t;


inline esp_err_t rmt_new_bytes_encoder(const rmt_bytes_encoder_config_t *config, rmt_encoder_handle_t *ret_encoder) {
	rmtStubRegistry.calls.push_back("rmt_new_bytes_encoder");
	if (RmtStubTakeFailure("rmt_new_bytes_encoder")) {
		return ESP_FAIL;
	}
	if (config == nullptr || ret_encoder == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	rmt_encoder_handle_t encoder = new rmt_encoder_t();
	encoder->kind = 1;
	RmtEncoderRecord record;
	record.handle = encoder;
	record.kind = 1;
	record.bit0 = config->bit0;
	record.bit1 = config->bit1;
	record.msbFirst = config->flags.msb_first;
	rmtStubRegistry.encoderRecords.push_back(record);
	rmtStubRegistry.liveHandles++;
	*ret_encoder = encoder;
	return ESP_OK;
}


inline esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t *config, rmt_encoder_handle_t *ret_encoder) {
	rmtStubRegistry.calls.push_back("rmt_new_copy_encoder");
	if (RmtStubTakeFailure("rmt_new_copy_encoder")) {
		return ESP_FAIL;
	}
	if (config == nullptr || ret_encoder == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	rmt_encoder_handle_t encoder = new rmt_encoder_t();
	encoder->kind = 2;
	RmtEncoderRecord record;
	record.handle = encoder;
	record.kind = 2;
	rmtStubRegistry.encoderRecords.push_back(record);
	rmtStubRegistry.liveHandles++;
	*ret_encoder = encoder;
	return ESP_OK;
}


inline esp_err_t rmt_del_encoder(rmt_encoder_handle_t encoder) {
	rmtStubRegistry.calls.push_back("rmt_del_encoder");
	if (RmtStubTakeFailure("rmt_del_encoder")) {
		return ESP_FAIL;
	}
	if (encoder == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	rmtStubRegistry.liveHandles--;
	delete encoder;
	return ESP_OK;
}
