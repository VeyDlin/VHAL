#pragma once
// Desktop stand-in for the ESP-IDF GPTimer driver API that GPTimerAdapterESP.h calls. The names, parameter lists and config
// layouts follow components/esp_driver_gptimer/include/driver/gptimer.h and gptimer_types.h of ESP-IDF v5.5.2. The driver's
// state machine is modelled, because the order of the calls is what the adapter's Deinitialization() must get right:
// enable moves INIT to ENABLE, start moves ENABLE to RUN, stop moves RUN back to ENABLE, disable moves ENABLE to INIT, and
// gptimer_del_timer() requires INIT, as gptimer_del_timer() in esp_driver_gptimer/src/gptimer.c does. Each call that the
// driver would reject returns ESP_ERR_INVALID_STATE and changes nothing. A test can make one named call fail once.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"


enum gptimer_clock_source_t {
	GPTIMER_CLK_SRC_APB = 0,
	GPTIMER_CLK_SRC_DEFAULT = GPTIMER_CLK_SRC_APB,
};


enum gptimer_count_direction_t {
	GPTIMER_COUNT_DOWN,
	GPTIMER_COUNT_UP,
};


enum gptimer_fsm_t {
	GPTIMER_FSM_INIT,
	GPTIMER_FSM_ENABLE,
	GPTIMER_FSM_RUN,
};


struct gptimer_t {
	gptimer_fsm_t fsm = GPTIMER_FSM_INIT;
	uint64_t count = 0;
};


typedef struct gptimer_t *gptimer_handle_t;


struct gptimer_alarm_event_data_t {
	uint64_t count_value;
	uint64_t alarm_value;
};


typedef bool (*gptimer_alarm_cb_t)(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *user_ctx);


struct gptimer_config_t {
	gptimer_clock_source_t clk_src;
	gptimer_count_direction_t direction;
	uint32_t resolution_hz;
	struct {
		uint32_t intr_shared: 1;
		uint32_t allow_pd: 1;
		uint32_t backup_before_sleep: 1;
	} flags;
};


struct gptimer_event_callbacks_t {
	gptimer_alarm_cb_t on_alarm;
};


struct gptimer_alarm_config_t {
	uint64_t alarm_count;
	uint64_t reload_count;
	struct {
		uint32_t auto_reload_on_alarm: 1;
	} flags;
};


// Every call the adapter makes, in the order it made them, with the handle it used. handleCount is the number of handles
// created and not yet deleted. failCall names one call (its name in the registry, or an empty string) that fails once.
struct GptimerStubRegistry {
	std::vector<const char*> calls;
	std::vector<gptimer_handle_t> callHandles;
	const char *failCall = "";
	int handleCount = 0;
	gptimer_handle_t lastHandle = nullptr;
	gptimer_alarm_cb_t alarmCallback = nullptr;
	void *alarmUserContext = nullptr;
};

inline GptimerStubRegistry gptimerStubRegistry;


// Reports whether the test asked this call to fail once, and clears the request.
inline bool GptimerStubTakeFailure(const char *name) {
	if (gptimerStubRegistry.failCall[0] != '\0'
			&& std::string(gptimerStubRegistry.failCall) == name) {
		gptimerStubRegistry.failCall = "";
		return true;
	}

	return false;
}


inline esp_err_t gptimer_new_timer(const gptimer_config_t *config, gptimer_handle_t *ret_timer) {
	gptimerStubRegistry.calls.push_back("gptimer_new_timer");
	if (config == nullptr || ret_timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	gptimer_handle_t timer = new gptimer_t();
	gptimerStubRegistry.handleCount++;
	gptimerStubRegistry.lastHandle = timer;
	*ret_timer = timer;
	return ESP_OK;
}


inline esp_err_t gptimer_del_timer(gptimer_handle_t timer) {
	gptimerStubRegistry.calls.push_back("gptimer_del_timer");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm != GPTIMER_FSM_INIT) {
		return ESP_ERR_INVALID_STATE;
	}

	gptimerStubRegistry.handleCount--;
	delete timer;
	return ESP_OK;
}


inline esp_err_t gptimer_set_raw_count(gptimer_handle_t timer, uint64_t value) {
	gptimerStubRegistry.calls.push_back("gptimer_set_raw_count");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	timer->count = value;
	return ESP_OK;
}


inline esp_err_t gptimer_get_raw_count(gptimer_handle_t timer, uint64_t *value) {
	gptimerStubRegistry.calls.push_back("gptimer_get_raw_count");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr || value == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	*value = timer->count;
	return ESP_OK;
}


inline esp_err_t gptimer_register_event_callbacks(gptimer_handle_t timer, const gptimer_event_callbacks_t *cbs, void *user_data) {
	gptimerStubRegistry.calls.push_back("gptimer_register_event_callbacks");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr || cbs == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	gptimerStubRegistry.alarmCallback = cbs->on_alarm;
	gptimerStubRegistry.alarmUserContext = user_data;
	return ESP_OK;
}


inline esp_err_t gptimer_set_alarm_action(gptimer_handle_t timer, const gptimer_alarm_config_t *config) {
	gptimerStubRegistry.calls.push_back("gptimer_set_alarm_action");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	(void)config;
	return ESP_OK;
}


inline esp_err_t gptimer_enable(gptimer_handle_t timer) {
	gptimerStubRegistry.calls.push_back("gptimer_enable");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm != GPTIMER_FSM_INIT) {
		return ESP_ERR_INVALID_STATE;
	}

	timer->fsm = GPTIMER_FSM_ENABLE;
	return ESP_OK;
}


inline esp_err_t gptimer_disable(gptimer_handle_t timer) {
	gptimerStubRegistry.calls.push_back("gptimer_disable");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm != GPTIMER_FSM_ENABLE) {
		return ESP_ERR_INVALID_STATE;
	}

	timer->fsm = GPTIMER_FSM_INIT;
	return ESP_OK;
}


inline esp_err_t gptimer_start(gptimer_handle_t timer) {
	gptimerStubRegistry.calls.push_back("gptimer_start");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm == GPTIMER_FSM_RUN) {
		return ESP_OK;
	}
	if (timer->fsm != GPTIMER_FSM_ENABLE) {
		return ESP_ERR_INVALID_STATE;
	}

	timer->fsm = GPTIMER_FSM_RUN;
	return ESP_OK;
}


inline esp_err_t gptimer_stop(gptimer_handle_t timer) {
	gptimerStubRegistry.calls.push_back("gptimer_stop");
	gptimerStubRegistry.callHandles.push_back(timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (GptimerStubTakeFailure("gptimer_stop")) {
		return ESP_FAIL;
	}
	if (timer->fsm == GPTIMER_FSM_ENABLE) {
		return ESP_OK;
	}
	if (timer->fsm != GPTIMER_FSM_RUN) {
		return ESP_ERR_INVALID_STATE;
	}

	timer->fsm = GPTIMER_FSM_ENABLE;
	return ESP_OK;
}
