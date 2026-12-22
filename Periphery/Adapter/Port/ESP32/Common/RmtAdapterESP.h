#pragma once
#include <Adapter/Port/ESP32/Adapter/RmtAdapter.h>
#include <Utilities/Callback/Function.h>
#include "soc/soc_caps.h"


using ARmt = class RmtAdapterESP;


// The ESP32 port of RmtAdapter, over one TX channel of the RMT driver. A frame is two transactions on the channel: the bytes, encoded by a
// bytes encoder with one symbol per bit, and then one symbol of the reset time, encoded by a copy encoder. The driver's end-of-transmission
// symbol (rmt_tx.c:610-624) holds the level set by eot_level, which is 0, so the line is low between frames. The reset symbol is two halves
// of the low level, each within the 15-bit duration limit of a symbol (rmt_types.h:31-35), as led_strip_encoder.c:106-112 splits it.
//
// The done callback runs in the interrupt of the driver (rmt_tx.h:20-27). It does not allocate and calls the handler only when the frame has
// ended. The callback is registered with the adapter as its context, so the adapter must outlive the channel: the destructor and
// Deinitialization() unregister it before the channel is deleted.
//
// The port does not support CONFIG_RMT_TX_ISR_CACHE_SAFE. With that option the driver refuses a done callback that is not in IRAM and an
// adapter context outside internal RAM (rmt_tx.c:513, 516), and a payload outside internal RAM (rmt_tx.c:534). The port returns
// invalidParameter for these, because the driver reports them as ESP_ERR_INVALID_ARG.
class RmtAdapterESP : public RmtAdapter {
private:
	static constexpr uint32 maxDurationTicks = 32767U;
	static constexpr uint32 nanosecondsPerSecond = 1000000000U;
	static constexpr uint32 microsecondsPerSecond = 1000000U;
	static constexpr uint32 transactionQueueDepth = 2U;

	rmt_channel_handle_t channel = nullptr;
	rmt_encoder_handle_t bytesEncoder = nullptr;
	rmt_encoder_handle_t resetEncoder = nullptr;
	bool channelEnabled = false;
	rmt_symbol_word_t resetSymbol = {};

	// The transactions of the frame that have not ended. Written by the thread and by the done callback, under System::CriticalSection.
	volatile uint8 transactionsPending = 0U;


public:
	RmtAdapterESP() = default;

	RmtAdapterESP(const RmtAdapterESP&) = delete;
	RmtAdapterESP& operator=(const RmtAdapterESP&) = delete;

	// Releases the handles still allocated, including the ones a failed Deinitialization() kept.
	~RmtAdapterESP() {
		if (channel != nullptr || bytesEncoder != nullptr || resetEncoder != nullptr) {
			Deinitialization();
		}
	}


	// Refuses the parameters before any call of the driver: a pin below zero, a bit half or a reset that rounds to a tick count outside the
	// limits, memorySymbols that is odd or below the chip's minimum, and DMA on a chip without it (notSupported). Then busy while a frame runs,
	// and the old channel and its encoders are freed before the new ones are made.
	ResultStatus SetParameters(Parameters val) override {
		ResultStatus status = CheckParameters(val);
		if (status != ResultStatus::ok) {
			return status;
		}
		if (IsBusy()) {
			return ResultStatus::busy;
		}

		status = ReleaseChannel();
		if (status != ResultStatus::ok) {
			return status;
		}

		parameters = val;
		peripheryState = PeripheryState::deinitialized;
		status = Initialization();
		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	// Queues the bytes and, when a reset time is set, the reset after them. Empty data is refused before any call of the driver. When the
	// reset cannot be queued, the bytes still go out and the status is returned; the frame then ends with the bytes.
	ResultStatus Transmit(const uint8* bytes, uint32 size) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}
		if (bytes == nullptr || size == 0U) {
			return ResultStatus::invalidParameter;
		}

		System::CriticalSection(true);
		bool frameRunning = transactionsPending != 0U;
		if (!frameRunning) {
			transactionsPending = static_cast<uint8>(resetEncoder != nullptr ? 2 : 1);
		}
		System::CriticalSection(false);
		if (frameRunning) {
			return ResultStatus::busy;
		}

		// The queue is nonblocking: a full queue is reported, and no wait of this call is unbounded.
		rmt_transmit_config_t transmitConfig = {};
		transmitConfig.flags.queue_nonblocking = 1U;
		esp_err_t result = rmt_transmit(channel, bytesEncoder, bytes, size, &transmitConfig);
		if (result != ESP_OK) {
			ClearPending();
			return MapError(result);
		}
		if (resetEncoder == nullptr) {
			return ResultStatus::ok;
		}

		result = rmt_transmit(channel, resetEncoder, &resetSymbol, sizeof(resetSymbol), &transmitConfig);
		if (result != ESP_OK) {
			EndTransaction();
			return MapError(result);
		}

		return ResultStatus::ok;
	}


	bool IsBusy() const override {
		return transactionsPending != 0U;
	}


	// Polls the adapter's own frame count, not the driver's queue: the driver moves a transaction to its complete queue before it calls the
	// done callback (rmt_tx.c:943-957), so the queue can read empty while the callback has not run yet. The wait sleeps 1 ms between polls and
	// gives up after timeoutMs of them, which is at least timeoutMs milliseconds on a port.
	ResultStatus Wait(uint32 timeoutMs) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		for (uint32 slept = 0U; IsBusy(); slept++) {
			if (slept >= timeoutMs) {
				return ResultStatus::timeout;
			}
			System::DelayMs(1U);
		}

		return ResultStatus::ok;
	}


	// Clears the done callback, so an interrupt that starts after this clear does not run the handler. Then it disables the channel, deletes
	// the channel and deletes the encoders. A frame that runs is cut, but on the classic ESP32 the driver's disable busy-waits until the
	// running symbol ends (rmt_tx.c:828-840), so this call can last as long as the peripheral takes to report the end. An interrupt that was
	// already running may call onComplete once after this call returns. A failing step returns error and leaves the adapter deinitialized:
	// the handles it did not free are kept, and a second call or the destructor frees them.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		peripheryState = PeripheryState::deinitialized;
		status = ReleaseChannel();
		if (status != ResultStatus::ok) {
			return status;
		}

		return AfterDeinitialization();
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CreateChannel();
		if (status == ResultStatus::ok) {
			status = CreateEncoders();
		}
		if (status == ResultStatus::ok) {
			status = EnableChannel();
		}
		if (status != ResultStatus::ok) {
			ResultStatus releaseStatus = ReleaseChannel();
			if (releaseStatus != ResultStatus::ok) {
				return releaseStatus;
			}
			return status;
		}

		return AfterInitialization();
	}


private:
	// Maps a status of the driver to a ResultStatus. ESP_ERR_NOT_FOUND means that no channel is free, and ESP_ERR_INVALID_ARG means that
	// the driver refuses a value.
	static ResultStatus MapError(esp_err_t result) {
		if (result == ESP_OK) {
			return ResultStatus::ok;
		}
		if (result == ESP_ERR_NOT_FOUND) {
			return ResultStatus::notAvailable;
		}
		if (result == ESP_ERR_INVALID_ARG) {
			return ResultStatus::invalidParameter;
		}
		if (result == ESP_ERR_NOT_SUPPORTED) {
			return ResultStatus::notSupported;
		}
		return ResultStatus::error;
	}


	static uint32 MemorySymbolsOf(uint32 requested) {
		if (requested == 0U) {
			return static_cast<uint32>(SOC_RMT_MEM_WORDS_PER_CHANNEL);
		}
		return requested;
	}


	// The ticks of a duration, rounded to the nearest tick, with a half tick rounded up. The product is 64-bit, so no duration overflows.
	static uint64 NanosecondsToTicks(uint32 nanoseconds, uint32 resolutionHz) {
		uint64 product = static_cast<uint64>(nanoseconds) * resolutionHz;
		return (product + nanosecondsPerSecond / 2U) / nanosecondsPerSecond;
	}


	static uint64 MicrosecondsToTicks(uint32 microseconds, uint32 resolutionHz) {
		uint64 product = static_cast<uint64>(microseconds) * resolutionHz;
		return (product + microsecondsPerSecond / 2U) / microsecondsPerSecond;
	}


	static bool IsSymbolTicks(uint64 ticks) {
		return ticks > 0U && ticks <= maxDurationTicks;
	}


	static bool IsResetTicks(uint64 ticks) {
		return ticks > 0U && ticks <= 2U * maxDurationTicks;
	}


	static bool HasValidTicks(const BitShape& shape, uint32 resolutionHz) {
		return IsSymbolTicks(NanosecondsToTicks(shape.highNanoseconds, resolutionHz))
			&& IsSymbolTicks(NanosecondsToTicks(shape.lowNanoseconds, resolutionHz));
	}


	static ResultStatus CheckParameters(const Parameters& val) {
		if (val.pin < 0) {
			return ResultStatus::invalidParameter;
		}

		uint32 memory = MemorySymbolsOf(val.memorySymbols);
		if ((memory % 2U) != 0U || memory < static_cast<uint32>(SOC_RMT_MEM_WORDS_PER_CHANNEL)) {
			return ResultStatus::invalidParameter;
		}

		if (!HasValidTicks(val.timing.zero, val.resolutionHz) || !HasValidTicks(val.timing.one, val.resolutionHz)) {
			return ResultStatus::invalidParameter;
		}

		if (val.timing.resetMicroseconds != 0U
				&& !IsResetTicks(MicrosecondsToTicks(val.timing.resetMicroseconds, val.resolutionHz))) {
			return ResultStatus::invalidParameter;
		}

#if !SOC_RMT_SUPPORT_DMA
		if (val.useDma) {
			return ResultStatus::notSupported;
		}
#endif

		return ResultStatus::ok;
	}


	// One bit value as one symbol: the high part on level 1 for duration0, then the low part on level 0 for duration1 (rmt_types.h:30-38).
	// The durations are at most 32767 ticks, which CheckParameters guarantees. The mask states the 15-bit width of each duration for the compiler.
	static rmt_symbol_word_t MakeBitSymbol(const BitShape& shape, uint32 resolutionHz) {
		rmt_symbol_word_t symbol = {};
		symbol.level0 = 1U;
		symbol.duration0 = NanosecondsToTicks(shape.highNanoseconds, resolutionHz) & maxDurationTicks;
		symbol.level1 = 0U;
		symbol.duration1 = NanosecondsToTicks(shape.lowNanoseconds, resolutionHz) & maxDurationTicks;
		return symbol;
	}


	// The reset as one symbol of two low halves. Each half is at most 32767 ticks, which the parameter check guarantees.
	static rmt_symbol_word_t MakeResetSymbol(uint64 resetTicks) {
		rmt_symbol_word_t symbol = {};
		symbol.level0 = 0U;
		symbol.duration0 = ((resetTicks + 1U) / 2U) & maxDurationTicks;
		symbol.level1 = 0U;
		symbol.duration1 = (resetTicks / 2U) & maxDurationTicks;
		return symbol;
	}


	ResultStatus CreateChannel() {
		rmt_tx_channel_config_t channelConfig = {};
		channelConfig.gpio_num = static_cast<gpio_num_t>(parameters.pin);
		channelConfig.clk_src = RMT_CLK_SRC_DEFAULT;
		channelConfig.resolution_hz = parameters.resolutionHz;
		channelConfig.mem_block_symbols = MemorySymbolsOf(parameters.memorySymbols);
		channelConfig.trans_queue_depth = transactionQueueDepth;
#if SOC_RMT_SUPPORT_DMA
		channelConfig.flags.with_dma = parameters.useDma ? 1U : 0U;
#endif

		esp_err_t result = rmt_new_tx_channel(&channelConfig, &channel);
		if (result != ESP_OK) {
			return MapError(result);
		}

		rmt_tx_event_callbacks_t callbacks = {};
		callbacks.on_trans_done = OnTransactionDone;
		return MapError(rmt_tx_register_event_callbacks(channel, &callbacks, this));
	}


	ResultStatus CreateEncoders() {
		rmt_bytes_encoder_config_t bytesConfig = {};
		bytesConfig.bit0 = MakeBitSymbol(parameters.timing.zero, parameters.resolutionHz);
		bytesConfig.bit1 = MakeBitSymbol(parameters.timing.one, parameters.resolutionHz);
		bytesConfig.flags.msb_first = 1U;
		esp_err_t result = rmt_new_bytes_encoder(&bytesConfig, &bytesEncoder);
		if (result != ESP_OK) {
			return MapError(result);
		}

		if (parameters.timing.resetMicroseconds == 0U) {
			return ResultStatus::ok;
		}

		resetSymbol = MakeResetSymbol(MicrosecondsToTicks(parameters.timing.resetMicroseconds, parameters.resolutionHz));
		rmt_copy_encoder_config_t copyConfig = {};
		return MapError(rmt_new_copy_encoder(&copyConfig, &resetEncoder));
	}


	ResultStatus EnableChannel() {
		esp_err_t result = rmt_enable(channel);
		if (result != ESP_OK) {
			return MapError(result);
		}

		channelEnabled = true;
		return ResultStatus::ok;
	}


	// Frees the channel and then the encoders. Each handle is cleared when it is freed, so a retry frees the rest.
	ResultStatus ReleaseChannel() {
		ResultStatus status = ReleaseDriverChannel();
		if (status != ResultStatus::ok) {
			return status;
		}

		return ReleaseEncoders();
	}


	// The done callback is cleared, the channel is disabled, the frame count is zeroed and the channel is deleted. The count is zeroed after
	// the disable, so IsBusy() reads true while the driver still reads the caller's bytes.
	ResultStatus ReleaseDriverChannel() {
		if (channel == nullptr) {
			return ResultStatus::ok;
		}

		rmt_tx_event_callbacks_t noCallbacks = {};
		if (rmt_tx_register_event_callbacks(channel, &noCallbacks, nullptr) != ESP_OK) {
			return ResultStatus::error;
		}

		if (channelEnabled) {
			if (rmt_disable(channel) != ESP_OK) {
				return ResultStatus::error;
			}
			channelEnabled = false;
		}

		ClearPending();
		if (rmt_del_channel(channel) != ESP_OK) {
			return ResultStatus::error;
		}
		channel = nullptr;
		return ResultStatus::ok;
	}


	ResultStatus ReleaseEncoders() {
		if (resetEncoder != nullptr) {
			if (rmt_del_encoder(resetEncoder) != ESP_OK) {
				return ResultStatus::error;
			}
			resetEncoder = nullptr;
		}

		if (bytesEncoder != nullptr) {
			if (rmt_del_encoder(bytesEncoder) != ESP_OK) {
				return ResultStatus::error;
			}
			bytesEncoder = nullptr;
		}

		return ResultStatus::ok;
	}


	void ClearPending() {
		System::CriticalSection(true);
		transactionsPending = 0U;
		System::CriticalSection(false);
	}


	// Counts one transaction as ended. The frame ends with its last transaction, and onComplete runs then. When the reset could not be
	// queued, this is called for the reset, so the frame ends with the bytes.
	void EndTransaction() {
		System::CriticalSection(true);
		bool frameEnded = false;
		if (transactionsPending != 0U) {
			transactionsPending = static_cast<uint8>(transactionsPending - 1U);
			frameEnded = (transactionsPending == 0U);
		}
		System::CriticalSection(false);

		if (frameEnded && onComplete) {
			onComplete();
		}
	}


	// The done callback of the driver. It is not in IRAM: the driver checks for IRAM only when its ISR cache-safe option is set (rmt_tx.c:512-514),
	// and the port does not set it. A frame ends in an interrupt, so the handler it calls must not block.
	static bool OnTransactionDone(rmt_channel_handle_t, const rmt_tx_done_event_data_t*, void* userContext) {
		RmtAdapterESP* self = static_cast<RmtAdapterESP*>(userContext);
		self->EndTransaction();
		return false;
	}
};
