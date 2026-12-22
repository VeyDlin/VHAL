#pragma once
// Desktop stand-in for the ESP-IDF RMT common API (driver/rmt_common.h, hal/rmt_types.h and driver/rmt_types.h, ESP-IDF v5.5.2)
// that RmtAdapterESP.h calls. The types follow the IDF layout. The registry records every call, the channels and encoders that
// are created and not yet deleted, and the transmissions the adapter queued, so a test can check what the adapter made and freed.
// A channel is enabled by rmt_enable() and disabled by rmt_disable(); rmt_del_channel() needs it disabled, as the IDF needs the
// channel in its init state. A transaction is queued by rmt_transmit() and ends when the test calls RmtStubFinishTransaction(),
// which plays the interrupt: it calls the done callback registered on the channel, as the driver does in its ISR.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"
#include "driver/gpio.h"
#include "soc/soc_caps.h"


typedef enum {
	RMT_CLK_SRC_APB = 0,
	RMT_CLK_SRC_DEFAULT = RMT_CLK_SRC_APB,
} rmt_clock_source_t;


// The IDF layout of one RMT symbol (hal/rmt_types.h:30-38): two levels and two 15-bit durations, in one 32-bit word.
typedef union {
	struct {
		uint16_t duration0 : 15;
		uint16_t level0 : 1;
		uint16_t duration1 : 15;
		uint16_t level1 : 1;
	};
	uint32_t val;
} rmt_symbol_word_t;


struct rmt_channel_t;
typedef rmt_channel_t *rmt_channel_handle_t;


struct rmt_encoder_t;
typedef rmt_encoder_t *rmt_encoder_handle_t;


// The event data of a finished transaction (driver/rmt_types.h). The stand-in reports zero symbols.
typedef struct {
	size_t num_symbols;
} rmt_tx_done_event_data_t;


typedef bool (*rmt_tx_done_callback_t)(rmt_channel_handle_t tx_chan, const rmt_tx_done_event_data_t *edata, void *user_ctx);


// One TX channel. The callback and its context are the ones the adapter registered; transactionsInFlight counts the queued
// transactions that have not ended.
struct rmt_channel_t {
	bool enabled = false;
	rmt_tx_done_callback_t onTransDone = nullptr;
	void *userData = nullptr;
	size_t transactionsInFlight = 0;
	size_t queueDepth = 0;
};


// One encoder. kind is 1 for a bytes encoder and 2 for a copy encoder.
struct rmt_encoder_t {
	int kind = 0;
};


// What rmt_new_tx_channel() was asked for, and the channel it returned.
struct RmtChannelRecord {
	rmt_channel_handle_t handle = nullptr;
	int gpio = -1;
	uint32_t resolutionHz = 0;
	size_t memBlockSymbols = 0;
	size_t transQueueDepth = 0;
	bool withDma = false;
	uint32_t interruptPriority = 0;
};


// What rmt_new_bytes_encoder() was asked for, and the encoder it returned.
struct RmtEncoderRecord {
	rmt_encoder_handle_t handle = nullptr;
	int kind = 0;
	rmt_symbol_word_t bit0 = {};
	rmt_symbol_word_t bit1 = {};
	uint32_t msbFirst = 0;
};


// One rmt_transmit() call that was accepted or refused: the encoder, the payload, and the transmit flags.
struct RmtTransmitRecord {
	rmt_channel_handle_t channel = nullptr;
	rmt_encoder_handle_t encoder = nullptr;
	const void *payload = nullptr;
	size_t payloadBytes = 0;
	uint32_t eotLevel = 0;
	uint32_t queueNonblocking = 0;
	bool queued = false;
};


// The registry. calls lists every call in order by its name. liveHandles counts the channels and encoders created and not yet
// deleted. channelsAvailable is the number of channels rmt_new_tx_channel() can still give out (ESP_ERR_NOT_FOUND at zero).
// failCall names one call that fails once. transmitCount counts rmt_transmit() calls since the last reset, and
// failTransmitNumber names the one (counted from 1) that fails once, 0 for none.
struct RmtStubRegistry {
	std::vector<std::string> calls;
	std::vector<RmtChannelRecord> channelRecords;
	std::vector<RmtEncoderRecord> encoderRecords;
	std::vector<RmtTransmitRecord> transmits;
	std::vector<rmt_channel_handle_t> inFlight;
	int liveHandles = 0;
	int channelsAvailable = 8;
	const char *failCall = "";
	int transmitCount = 0;
	int failTransmitNumber = 0;
	// When set, rmt_transmit() that fails by failTransmitNumber first ends the oldest queued transaction, as an interrupt would.
	bool endQueuedOnFailure = false;
	// When set, the next rmt_disable() plays an interrupt that ends every queued transaction: the done callback runs once for each, before
	// the channel is disabled. The entries stay in inFlight until rmt_del_channel() drops them.
	bool doneInterruptOnDisable = false;
};


inline RmtStubRegistry rmtStubRegistry;


// Reports whether the test asked this call to fail once, and clears the request.
inline bool RmtStubTakeFailure(const char *name) {
	if (rmtStubRegistry.failCall[0] != '\0' && std::string(rmtStubRegistry.failCall) == name) {
		rmtStubRegistry.failCall = "";
		return true;
	}

	return false;
}


// Plays the interrupt for the oldest queued transaction: it ends, and the done callback of its channel runs with the channel's
// context. Returns false when no transaction is queued.
inline bool RmtStubFinishTransaction() {
	if (rmtStubRegistry.inFlight.empty()) {
		return false;
	}

	rmt_channel_handle_t channel = rmtStubRegistry.inFlight.front();
	rmtStubRegistry.inFlight.erase(rmtStubRegistry.inFlight.begin());
	channel->transactionsInFlight--;
	if (channel->onTransDone != nullptr) {
		rmt_tx_done_event_data_t eventData = {};
		channel->onTransDone(channel, &eventData, channel->userData);
	}
	return true;
}


inline esp_err_t rmt_enable(rmt_channel_handle_t channel) {
	rmtStubRegistry.calls.push_back("rmt_enable");
	if (RmtStubTakeFailure("rmt_enable")) {
		return ESP_FAIL;
	}
	if (channel == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (channel->enabled) {
		return ESP_ERR_INVALID_STATE;
	}

	channel->enabled = true;
	return ESP_OK;
}


inline esp_err_t rmt_disable(rmt_channel_handle_t channel) {
	rmtStubRegistry.calls.push_back("rmt_disable");
	if (RmtStubTakeFailure("rmt_disable")) {
		return ESP_FAIL;
	}
	if (channel == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!channel->enabled) {
		return ESP_ERR_INVALID_STATE;
	}

	channel->enabled = false;
	if (rmtStubRegistry.doneInterruptOnDisable) {
		rmtStubRegistry.doneInterruptOnDisable = false;
		while (channel->onTransDone != nullptr && channel->transactionsInFlight > 0) {
			channel->transactionsInFlight--;
			rmt_tx_done_event_data_t eventData = {};
			channel->onTransDone(channel, &eventData, channel->userData);
		}
	}
	return ESP_OK;
}


inline esp_err_t rmt_del_channel(rmt_channel_handle_t channel) {
	rmtStubRegistry.calls.push_back("rmt_del_channel");
	if (RmtStubTakeFailure("rmt_del_channel")) {
		return ESP_FAIL;
	}
	if (channel == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (channel->enabled) {
		return ESP_ERR_INVALID_STATE;
	}

	rmtStubRegistry.liveHandles--;
	rmtStubRegistry.channelsAvailable++;
	for (std::vector<rmt_channel_handle_t>::iterator it = rmtStubRegistry.inFlight.begin(); it != rmtStubRegistry.inFlight.end();) {
		if (*it == channel) {
			it = rmtStubRegistry.inFlight.erase(it);
		} else {
			++it;
		}
	}
	delete channel;
	return ESP_OK;
}
