#pragma once
// Desktop stand-in for the ESP-IDF MCPWM driver API that MCPWMAdapterESP.h calls. The names, signatures, enumerators and config
// layouts follow components/esp_driver_mcpwm/include/driver/*.h and hal/include/hal/mcpwm_types.h of ESP-IDF v5.5.2. The objects
// are modelled with the rules that decide the call order: a timer is enabled (INIT to ENABLE) before it is started, it is
// stopped, then disabled (ENABLE to INIT), and only an INIT timer can be deleted; an operator can be deleted only after its
// comparators and generators, as mcpwm_del_operator() in esp_driver_mcpwm/src/mcpwm_oper.c checks. The stub records each call with
// the handle it used. failCall names one call that fails once, and the live counts show what the adapter still holds.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"



enum mcpwm_timer_direction_t {
	MCPWM_TIMER_DIRECTION_UP,
	MCPWM_TIMER_DIRECTION_DOWN,
};


enum mcpwm_timer_event_t {
	MCPWM_TIMER_EVENT_EMPTY,
	MCPWM_TIMER_EVENT_FULL,
	MCPWM_TIMER_EVENT_INVALID,
};


enum mcpwm_timer_count_mode_t {
	MCPWM_TIMER_COUNT_MODE_PAUSE,
	MCPWM_TIMER_COUNT_MODE_UP,
	MCPWM_TIMER_COUNT_MODE_DOWN,
	MCPWM_TIMER_COUNT_MODE_UP_DOWN,
};


enum mcpwm_timer_start_stop_cmd_t {
	MCPWM_TIMER_STOP_EMPTY,
	MCPWM_TIMER_STOP_FULL,
	MCPWM_TIMER_START_NO_STOP,
	MCPWM_TIMER_START_STOP_EMPTY,
	MCPWM_TIMER_START_STOP_FULL,
};


enum mcpwm_generator_action_t {
	MCPWM_GEN_ACTION_KEEP,
	MCPWM_GEN_ACTION_LOW,
	MCPWM_GEN_ACTION_HIGH,
	MCPWM_GEN_ACTION_TOGGLE,
};


enum mcpwm_timer_clock_source_t {
	MCPWM_TIMER_CLK_SRC_DEFAULT = 0,
};


struct mcpwm_timer_config_t {
	int group_id;
	mcpwm_timer_clock_source_t clk_src;
	uint32_t resolution_hz;
	mcpwm_timer_count_mode_t count_mode;
	uint32_t period_ticks;
	int intr_priority;
	struct {
		uint32_t update_period_on_empty: 1;
		uint32_t update_period_on_sync: 1;
		uint32_t allow_pd: 1;
	} flags;
};


struct mcpwm_operator_config_t {
	int group_id;
	struct {
		uint32_t update_gen_action_on_sync: 1;
		uint32_t update_dead_time_on_sync: 1;
	} flags;
};


struct mcpwm_comparator_config_t {
	struct {
		uint32_t update_cmp_on_tez: 1;
		uint32_t update_cmp_on_sync: 1;
		uint32_t update_cmp_on_sync_flag: 1;
	} flags;
};


struct mcpwm_generator_config_t {
	int gen_gpio_num;
	struct {
		uint32_t invert_pwm: 1;
		uint32_t io_loop_back: 1;
		uint32_t io_od_mode: 1;
		uint32_t pull_up: 1;
		uint32_t pull_down: 1;
	} flags;
};


struct mcpwm_dead_time_config_t {
	uint32_t posedge_delay_ticks;
	uint32_t negedge_delay_ticks;
	struct {
		uint32_t invert_output: 1;
	} flags;
};


struct mcpwm_gen_timer_event_action_t {
	mcpwm_timer_direction_t direction;
	mcpwm_timer_event_t event;
	mcpwm_generator_action_t action;
};


#define MCPWM_GEN_TIMER_EVENT_ACTION(dir, ev, act) \
	(mcpwm_gen_timer_event_action_t) { .direction = dir, .event = ev, .action = act }


typedef struct mcpwm_timer_t *mcpwm_timer_handle_t;
typedef struct mcpwm_oper_t *mcpwm_oper_handle_t;
typedef struct mcpwm_cmpr_t *mcpwm_cmpr_handle_t;
typedef struct mcpwm_gen_t *mcpwm_gen_handle_t;


struct mcpwm_gen_compare_event_action_t {
	mcpwm_timer_direction_t direction;
	mcpwm_cmpr_handle_t comparator;
	mcpwm_generator_action_t action;
};


#define MCPWM_GEN_COMPARE_EVENT_ACTION(dir, cmp, act) \
	(mcpwm_gen_compare_event_action_t) { .direction = dir, .comparator = cmp, .action = act }


struct mcpwm_timer_t {
	int fsm = 0;
	mcpwm_oper_handle_t oper = nullptr;
};


struct mcpwm_oper_t {
	int comparatorCount = 0;
	int generatorCount = 0;
};


struct mcpwm_cmpr_t {
	mcpwm_oper_handle_t oper = nullptr;
};


struct mcpwm_gen_t {
	mcpwm_oper_handle_t oper = nullptr;
	int gpio = -1;
};


// The timer states of the driver: INIT (not enabled) and ENABLE. A start command does not change the state; it is the timer.
enum McpwmTimerFsm {
	MCPWM_FSM_INIT = 0,
	MCPWM_FSM_ENABLE = 1,
};


struct McpwmStubRegistry {
	std::vector<std::string> calls;
	std::vector<const void*> callHandles;
	const char *failCall = "";
	int liveTimers = 0;
	int liveOperators = 0;
	int liveComparators = 0;
	int liveGenerators = 0;
	mcpwm_timer_handle_t lastTimer = nullptr;
};

inline McpwmStubRegistry mcpwmStubRegistry;


// Records one call and the handle it used, and reports whether the test asked this call to fail once.
inline bool McpwmStubRecord(const char *name, const void *handle) {
	mcpwmStubRegistry.calls.push_back(name);
	mcpwmStubRegistry.callHandles.push_back(handle);
	if (mcpwmStubRegistry.failCall[0] != '\0' && std::string(mcpwmStubRegistry.failCall) == name) {
		mcpwmStubRegistry.failCall = "";
		return true;
	}

	return false;
}


inline esp_err_t mcpwm_new_timer(const mcpwm_timer_config_t *config, mcpwm_timer_handle_t *ret_timer) {
	McpwmStubRecord("mcpwm_new_timer", nullptr);
	if (config == nullptr || ret_timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	mcpwm_timer_handle_t timer = new mcpwm_timer_t();
	mcpwmStubRegistry.liveTimers++;
	mcpwmStubRegistry.lastTimer = timer;
	*ret_timer = timer;
	return ESP_OK;
}


inline esp_err_t mcpwm_del_timer(mcpwm_timer_handle_t timer) {
	McpwmStubRecord("mcpwm_del_timer", timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm != MCPWM_FSM_INIT) {
		return ESP_ERR_INVALID_STATE;
	}

	mcpwmStubRegistry.liveTimers--;
	delete timer;
	return ESP_OK;
}


inline esp_err_t mcpwm_timer_enable(mcpwm_timer_handle_t timer) {
	McpwmStubRecord("mcpwm_timer_enable", timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm != MCPWM_FSM_INIT) {
		return ESP_ERR_INVALID_STATE;
	}

	timer->fsm = MCPWM_FSM_ENABLE;
	return ESP_OK;
}


inline esp_err_t mcpwm_timer_disable(mcpwm_timer_handle_t timer) {
	if (McpwmStubRecord("mcpwm_timer_disable", timer)) {
		return ESP_FAIL;
	}
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm != MCPWM_FSM_ENABLE) {
		return ESP_ERR_INVALID_STATE;
	}

	timer->fsm = MCPWM_FSM_INIT;
	return ESP_OK;
}


inline esp_err_t mcpwm_timer_start_stop(mcpwm_timer_handle_t timer, mcpwm_timer_start_stop_cmd_t command) {
	McpwmStubRecord("mcpwm_timer_start_stop", timer);
	if (timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (timer->fsm != MCPWM_FSM_ENABLE) {
		return ESP_ERR_INVALID_STATE;
	}

	(void)command;
	return ESP_OK;
}


inline esp_err_t mcpwm_new_operator(const mcpwm_operator_config_t *config, mcpwm_oper_handle_t *ret_oper) {
	McpwmStubRecord("mcpwm_new_operator", nullptr);
	if (config == nullptr || ret_oper == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	*ret_oper = new mcpwm_oper_t();
	mcpwmStubRegistry.liveOperators++;
	return ESP_OK;
}


inline esp_err_t mcpwm_del_operator(mcpwm_oper_handle_t oper) {
	McpwmStubRecord("mcpwm_del_operator", oper);
	if (oper == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (oper->comparatorCount != 0 || oper->generatorCount != 0) {
		return ESP_ERR_INVALID_STATE;
	}

	mcpwmStubRegistry.liveOperators--;
	delete oper;
	return ESP_OK;
}


inline esp_err_t mcpwm_operator_connect_timer(mcpwm_oper_handle_t oper, mcpwm_timer_handle_t timer) {
	if (McpwmStubRecord("mcpwm_operator_connect_timer", oper)) {
		return ESP_FAIL;
	}
	if (oper == nullptr || timer == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	timer->oper = oper;
	return ESP_OK;
}


inline esp_err_t mcpwm_new_comparator(mcpwm_oper_handle_t oper, const mcpwm_comparator_config_t *config, mcpwm_cmpr_handle_t *ret_cmpr) {
	McpwmStubRecord("mcpwm_new_comparator", oper);
	if (oper == nullptr || config == nullptr || ret_cmpr == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	mcpwm_cmpr_handle_t cmpr = new mcpwm_cmpr_t();
	cmpr->oper = oper;
	oper->comparatorCount++;
	mcpwmStubRegistry.liveComparators++;
	*ret_cmpr = cmpr;
	return ESP_OK;
}


inline esp_err_t mcpwm_comparator_set_compare_value(mcpwm_cmpr_handle_t cmpr, uint32_t cmp_ticks) {
	McpwmStubRecord("mcpwm_comparator_set_compare_value", cmpr);
	(void)cmp_ticks;
	if (cmpr == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	return ESP_OK;
}


inline esp_err_t mcpwm_del_comparator(mcpwm_cmpr_handle_t cmpr) {
	if (McpwmStubRecord("mcpwm_del_comparator", cmpr)) {
		return ESP_FAIL;
	}
	if (cmpr == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	cmpr->oper->comparatorCount--;
	mcpwmStubRegistry.liveComparators--;
	delete cmpr;
	return ESP_OK;
}


inline esp_err_t mcpwm_new_generator(mcpwm_oper_handle_t oper, const mcpwm_generator_config_t *config, mcpwm_gen_handle_t *ret_gen) {
	McpwmStubRecord("mcpwm_new_generator", oper);
	if (oper == nullptr || config == nullptr || ret_gen == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	mcpwm_gen_handle_t gen = new mcpwm_gen_t();
	gen->oper = oper;
	gen->gpio = config->gen_gpio_num;
	oper->generatorCount++;
	mcpwmStubRegistry.liveGenerators++;
	*ret_gen = gen;
	return ESP_OK;
}


// Generator actions are applied per generator; the stub only checks that the generator exists.
inline esp_err_t mcpwm_generator_set_action_on_timer_event(mcpwm_gen_handle_t gen, mcpwm_gen_timer_event_action_t ev_act) {
	McpwmStubRecord("mcpwm_generator_set_action_on_timer_event", gen);
	(void)ev_act;
	if (gen == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	return ESP_OK;
}


inline esp_err_t mcpwm_generator_set_action_on_compare_event(mcpwm_gen_handle_t gen, mcpwm_gen_compare_event_action_t ev_act) {
	McpwmStubRecord("mcpwm_generator_set_action_on_compare_event", gen);
	(void)ev_act;
	if (gen == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	return ESP_OK;
}


inline esp_err_t mcpwm_generator_set_dead_time(mcpwm_gen_handle_t in_generator, mcpwm_gen_handle_t out_generator, const mcpwm_dead_time_config_t *config) {
	McpwmStubRecord("mcpwm_generator_set_dead_time", in_generator);
	(void)out_generator;
	(void)config;
	if (in_generator == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	return ESP_OK;
}


inline esp_err_t mcpwm_del_generator(mcpwm_gen_handle_t gen) {
	if (McpwmStubRecord("mcpwm_del_generator", gen)) {
		return ESP_FAIL;
	}
	if (gen == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	gen->oper->generatorCount--;
	mcpwmStubRegistry.liveGenerators--;
	delete gen;
	return ESP_OK;
}
