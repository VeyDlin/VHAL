#pragma once
// Desktop stand-in for ESP-IDF's esp_system/include/esp_task_wdt.h (v5.5.2): the config struct and the calls the IWDG adapter
// makes. The registry keeps the TWDT running flag and the subscribed tasks. Subscribing or releasing a task that is not in the
// right state fails the way task_wdt.c does: add fails on a subscribed task, delete and reset fail on an unknown task. failCall
// names one call that fails once, so a test can see that a failed release keeps the subscription.
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"
#include "freertos/task.h"


typedef struct {
	uint32_t timeout_ms;
	uint32_t idle_core_mask;
	bool trigger_panic;
} esp_task_wdt_config_t;


struct TaskWdtStubRegistry {
	bool running = false;
	std::vector<std::string> calls;
	std::vector<TaskHandle_t> callHandles;
	std::vector<TaskHandle_t> subscribed;
	std::string failCall;
};


inline TaskWdtStubRegistry taskWdtStubRegistry;


inline bool TaskWdtStubFails(const char *name) {
	if (!taskWdtStubRegistry.failCall.empty() && taskWdtStubRegistry.failCall == name) {
		taskWdtStubRegistry.failCall.clear();
		return true;
	}

	return false;
}


inline esp_err_t esp_task_wdt_init(const esp_task_wdt_config_t *config) {
	(void)config;
	taskWdtStubRegistry.calls.push_back("init");
	if (TaskWdtStubFails("init")) {
		return ESP_FAIL;
	}
	taskWdtStubRegistry.running = true;
	return ESP_OK;
}


inline esp_err_t esp_task_wdt_reconfigure(const esp_task_wdt_config_t *config) {
	(void)config;
	taskWdtStubRegistry.calls.push_back("reconfigure");
	if (TaskWdtStubFails("reconfigure")) {
		return ESP_FAIL;
	}
	if (!taskWdtStubRegistry.running) {
		return ESP_ERR_INVALID_STATE;
	}
	return ESP_OK;
}


inline esp_err_t esp_task_wdt_add(TaskHandle_t task_handle) {
	if (task_handle == nullptr) {
		task_handle = freertosCurrentTask;
	}
	taskWdtStubRegistry.calls.push_back("add");
	taskWdtStubRegistry.callHandles.push_back(task_handle);
	if (!taskWdtStubRegistry.running) {
		return ESP_ERR_INVALID_STATE;
	}
	for (TaskHandle_t subscribed : taskWdtStubRegistry.subscribed) {
		if (subscribed == task_handle) {
			return ESP_ERR_INVALID_ARG;
		}
	}
	taskWdtStubRegistry.subscribed.push_back(task_handle);
	return ESP_OK;
}


inline esp_err_t esp_task_wdt_reset(void) {
	TaskHandle_t task = freertosCurrentTask;
	taskWdtStubRegistry.calls.push_back("reset");
	taskWdtStubRegistry.callHandles.push_back(task);
	for (TaskHandle_t subscribed : taskWdtStubRegistry.subscribed) {
		if (subscribed == task) {
			return ESP_OK;
		}
	}
	return ESP_ERR_NOT_FOUND;
}


inline esp_err_t esp_task_wdt_delete(TaskHandle_t task_handle) {
	if (task_handle == nullptr) {
		task_handle = freertosCurrentTask;
	}
	taskWdtStubRegistry.calls.push_back("delete");
	taskWdtStubRegistry.callHandles.push_back(task_handle);
	if (TaskWdtStubFails("delete")) {
		return ESP_FAIL;
	}
	for (auto it = taskWdtStubRegistry.subscribed.begin(); it != taskWdtStubRegistry.subscribed.end(); ++it) {
		if (*it == task_handle) {
			taskWdtStubRegistry.subscribed.erase(it);
			return ESP_OK;
		}
	}
	return ESP_ERR_NOT_FOUND;
}
