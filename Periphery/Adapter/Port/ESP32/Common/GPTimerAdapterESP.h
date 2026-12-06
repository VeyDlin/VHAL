#pragma once
#include <Adapter/Port/ESP32/Adapter/GPTimerAdapter.h>


using AGPTimer = class GPTimerAdapterESP;


class GPTimerAdapterESP : public GPTimerAdapter {
public:
	GPTimerAdapterESP() = default;

	~GPTimerAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	ResultStatus SetParameters(Parameters val) override {
		parameters = val;
		ResultStatus status = Initialization();
		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	// Stops, disables and deletes the timer. gptimer_stop() is a no-op on an enabled timer, gptimer_disable() needs the enabled
	// state and gptimer_del_timer() needs the init state (esp_driver_gptimer/src/gptimer.c, gptimer_stop, gptimer_disable and
	// gptimer_del_timer), so the order is fixed. A failing call returns error with the handle kept, so a retry can finish.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (timerHandle) {
			if (gptimer_stop(timerHandle) != ESP_OK) {
				return ResultStatus::error;
			}
			if (gptimer_disable(timerHandle) != ESP_OK) {
				return ResultStatus::error;
			}
			if (gptimer_del_timer(timerHandle) != ESP_OK) {
				return ResultStatus::error;
			}
			timerHandle = nullptr;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus Start() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (!timerHandle) {
			return ResultStatus::error;
		}
		return (gptimer_start(timerHandle) == ESP_OK) ? ResultStatus::ok : ResultStatus::error;
	}


	ResultStatus Stop() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (!timerHandle) {
			return ResultStatus::error;
		}
		return (gptimer_stop(timerHandle) == ESP_OK) ? ResultStatus::ok : ResultStatus::error;
	}


	ResultStatus SetAlarm(uint64 alarm, bool reload) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ConfigureAlarm(alarm, reload);
	}


	ResultStatus SetCount(uint64 count) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (!timerHandle) {
			return ResultStatus::error;
		}
		return (gptimer_set_raw_count(timerHandle, count) == ESP_OK) ? ResultStatus::ok : ResultStatus::error;
	}


	uint64 GetCount() override {
		uint64_t count = 0;
		if (timerHandle) {
			gptimer_get_raw_count(timerHandle, &count);
		}
		return count;
	}


protected:
	gptimer_handle_t timerHandle = nullptr;

	ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (timerHandle) {
			gptimer_stop(timerHandle);
			gptimer_disable(timerHandle);
			gptimer_del_timer(timerHandle);
			timerHandle = nullptr;
		}

		gptimer_config_t config = {};
		config.clk_src = GPTIMER_CLK_SRC_DEFAULT;
		config.direction = CastDirection();
		config.resolution_hz = parameters.resolutionHz;

		if (gptimer_new_timer(&config, &timerHandle) != ESP_OK) {
			return ResultStatus::error;
		}

		gptimer_event_callbacks_t cbs = {};
		cbs.on_alarm = AlarmCallback;

		if (gptimer_register_event_callbacks(timerHandle, &cbs, this) != ESP_OK) {
			return ResultStatus::error;
		}

		if (gptimer_enable(timerHandle) != ESP_OK) {
			return ResultStatus::error;
		}

		if (parameters.alarmCount > 0) {
			status = ConfigureAlarm(parameters.alarmCount, parameters.autoReload);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return AfterInitialization();
	}


	// The alarm part of SetAlarm() without its noInit check, so Initialization() can arm the alarm while the state is still
	// deinitialized after Deinitialization().
	ResultStatus ConfigureAlarm(uint64 alarm, bool reload) {
		if (!timerHandle) {
			return ResultStatus::error;
		}
		parameters.alarmCount = alarm;
		parameters.autoReload = reload;

		gptimer_alarm_config_t alarm_config = {};
		alarm_config.alarm_count = alarm;
		alarm_config.reload_count = 0;
		alarm_config.flags.auto_reload_on_alarm = reload;

		return (gptimer_set_alarm_action(timerHandle, &alarm_config) == ESP_OK) ? ResultStatus::ok : ResultStatus::error;
	}


private:
	gptimer_count_direction_t CastDirection() const {
		switch (parameters.direction) {
			case CountDirection::Up:   return GPTIMER_COUNT_UP;
			case CountDirection::Down: return GPTIMER_COUNT_DOWN;
		}
		return GPTIMER_COUNT_UP;
	}

	// Deliberately not IRAM_ATTR: it calls onAlarm, which lives in flash anyway, and an in-class function placed in
	// IRAM fails to link on Xtensa as soon as it needs a literal that the linker cannot relax away. This rules out
	// CONFIG_GPTIMER_ISR_CACHE_SAFE, which requires the whole callback chain to be in IRAM.
	static bool AlarmCallback(gptimer_handle_t, const gptimer_alarm_event_data_t *, void *user_ctx) {
		auto *self = static_cast<GPTimerAdapterESP*>(user_ctx);
		if (self->onAlarm) {
			self->onAlarm();
		}
		return false;
	}
};
