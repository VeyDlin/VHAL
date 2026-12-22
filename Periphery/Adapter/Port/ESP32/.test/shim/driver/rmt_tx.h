#pragma once
// Desktop stand-in for the ESP-IDF RMT TX API (driver/rmt_tx.h, ESP-IDF v5.5.2) that RmtAdapterESP.h calls: the channel config
// (rmt_tx.h:32-51), the transmit config (rmt_tx.h:56-62), the callback group (rmt_tx.h:20-27), and rmt_new_tx_channel(),
// rmt_transmit() and rmt_tx_register_event_callbacks(). The channel is modelled the way the driver checks it: a transmit needs
// the channel enabled, and a transmit into a full queue fails with ESP_ERR_INVALID_STATE. The stand-in does not block, so queue_nonblocking
// is recorded and has no other effect. The stand-in does not start the transmission: the test ends it with RmtStubFinishTransaction()
// (rmt_common.h). The channel config is refused as the driver refuses it (rmt_tx.c:242-244): a zero resolution or queue depth, a pin
// below zero (the stand-in cannot check the pin against the chip's output pins), and mem_block_symbols that is odd or below
// SOC_RMT_MEM_WORDS_PER_CHANNEL.
#include "driver/rmt_common.h"
#include "driver/rmt_encoder.h"


typedef struct {
	gpio_num_t gpio_num;
	rmt_clock_source_t clk_src;
	uint32_t resolution_hz;
	size_t mem_block_symbols;
	size_t trans_queue_depth;
	int intr_priority;
	struct {
		uint32_t invert_out: 1;
		uint32_t with_dma: 1;
		uint32_t io_loop_back: 1;
		uint32_t io_od_mode: 1;
		uint32_t allow_pd: 1;
		uint32_t init_level: 1;
	} flags;
} rmt_tx_channel_config_t;


typedef struct {
	int loop_count;
	struct {
		uint32_t eot_level : 1;
		uint32_t queue_nonblocking : 1;
	} flags;
} rmt_transmit_config_t;


typedef struct {
	rmt_tx_done_callback_t on_trans_done;
} rmt_tx_event_callbacks_t;


inline esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *config, rmt_channel_handle_t *ret_chan) {
	rmtStubRegistry.calls.push_back("rmt_new_tx_channel");
	if (RmtStubTakeFailure("rmt_new_tx_channel")) {
		return ESP_FAIL;
	}
	if (config == nullptr || ret_chan == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (config->resolution_hz == 0U || config->trans_queue_depth == 0U || config->gpio_num < 0) {
		return ESP_ERR_INVALID_ARG;
	}
	if (config->mem_block_symbols % 2U != 0U || config->mem_block_symbols < static_cast<size_t>(SOC_RMT_MEM_WORDS_PER_CHANNEL)) {
		return ESP_ERR_INVALID_ARG;
	}
	if (rmtStubRegistry.channelsAvailable == 0) {
		return ESP_ERR_NOT_FOUND;
	}

	rmt_channel_handle_t channel = new rmt_channel_t();
	channel->queueDepth = config->trans_queue_depth;
	RmtChannelRecord record;
	record.handle = channel;
	record.gpio = config->gpio_num;
	record.resolutionHz = config->resolution_hz;
	record.memBlockSymbols = config->mem_block_symbols;
	record.transQueueDepth = config->trans_queue_depth;
	record.withDma = config->flags.with_dma != 0;
	record.interruptPriority = static_cast<uint32_t>(config->intr_priority);
	rmtStubRegistry.channelRecords.push_back(record);
	rmtStubRegistry.liveHandles++;
	rmtStubRegistry.channelsAvailable--;
	*ret_chan = channel;
	return ESP_OK;
}


inline esp_err_t rmt_tx_register_event_callbacks(rmt_channel_handle_t channel, const rmt_tx_event_callbacks_t *cbs, void *user_data) {
	rmtStubRegistry.calls.push_back("rmt_tx_register_event_callbacks");
	if (RmtStubTakeFailure("rmt_tx_register_event_callbacks")) {
		return ESP_FAIL;
	}
	if (channel == nullptr || cbs == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	channel->onTransDone = cbs->on_trans_done;
	channel->userData = user_data;
	return ESP_OK;
}


inline esp_err_t rmt_transmit(rmt_channel_handle_t channel, rmt_encoder_handle_t encoder, const void *payload, size_t payload_bytes, const rmt_transmit_config_t *config) {
	rmtStubRegistry.calls.push_back("rmt_transmit");
	rmtStubRegistry.transmitCount++;
	bool failsOnce = rmtStubRegistry.transmitCount == rmtStubRegistry.failTransmitNumber;
	if (RmtStubTakeFailure("rmt_transmit") || failsOnce) {
		if (failsOnce && rmtStubRegistry.endQueuedOnFailure) {
			RmtStubFinishTransaction();
		}
		return ESP_FAIL;
	}
	if (channel == nullptr || encoder == nullptr || payload == nullptr || config == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	RmtTransmitRecord record;
	record.channel = channel;
	record.encoder = encoder;
	record.payload = payload;
	record.payloadBytes = payload_bytes;
	record.eotLevel = config->flags.eot_level;
	record.queueNonblocking = config->flags.queue_nonblocking;
	if (!channel->enabled) {
		rmtStubRegistry.transmits.push_back(record);
		return ESP_ERR_INVALID_STATE;
	}
	if (channel->transactionsInFlight >= channel->queueDepth) {
		rmtStubRegistry.transmits.push_back(record);
		return ESP_ERR_INVALID_STATE;
	}

	record.queued = true;
	rmtStubRegistry.transmits.push_back(record);
	channel->transactionsInFlight++;
	rmtStubRegistry.inFlight.push_back(channel);
	return ESP_OK;
}
