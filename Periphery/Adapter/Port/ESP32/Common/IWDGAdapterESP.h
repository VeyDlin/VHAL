#pragma once
#include <Adapter/IWDGAdapter.h>


using AIWDG = class IWDGAdapterESP;


// IWDG interface over the ESP-IDF task watchdog (TWDT). The deadline is the TWDT timeout. Start subscribes the
// calling task, so Reset must be called from that same task. A missed deadline triggers a panic and a reset.
class IWDGAdapterESP : public IWDGAdapter<void> {
public:
	IWDGAdapterESP() = default;

	~IWDGAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	void Start() override {
		TaskHandle_t task = xTaskGetCurrentTaskHandle();
		ESP_ERROR_CHECK(esp_task_wdt_add(task));
		subscribedTask = task;
		Reset();
	}


	// A task that is not subscribed has nothing to feed: esp_task_wdt_reset() would return an error, and ESP_ERROR_CHECK would abort.
	// That is the case before Start() and after Deinitialization().
	void Reset() override {
		if (subscribedTask == nullptr) {
			return;
		}

		ESP_ERROR_CHECK(esp_task_wdt_reset());
	}


	uint32 GetDeadlineMs() const override {
		return parameters.minDeadlineMs;
	}


	// Releases the task that Start() subscribed. esp_task_wdt_delete() in esp_system/task_wdt/task_wdt.c removes that entry, and
	// stops the timer when no entry is left. The watchdog itself keeps running, because Initialization() reconfigures it for every
	// user of the TWDT. With no subscription the adapter has nothing to undo, so it returns notSupported with no hook.
	ResultStatus Deinitialization() override {
		if (subscribedTask == nullptr) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (esp_task_wdt_delete(subscribedTask) != ESP_OK) {
			return ResultStatus::error;
		}

		subscribedTask = nullptr;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// The task that Start() subscribed, so Deinitialization() can release it from any task.
	TaskHandle_t subscribedTask = nullptr;

	ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		esp_task_wdt_config_t config = {};
		config.timeout_ms = parameters.minDeadlineMs;
		config.idle_core_mask = (1U << portNUM_PROCESSORS) - 1U;
		config.trigger_panic = true;

		// ESP-IDF may already run the TWDT (CONFIG_ESP_TASK_WDT_INIT); otherwise it is created here.
		esp_err_t result = esp_task_wdt_reconfigure(&config);
		if (result == ESP_ERR_INVALID_STATE) {
			result = esp_task_wdt_init(&config);
		}
		if (result != ESP_OK) {
			return ResultStatus::error;
		}

		return AfterInitialization();
	}


	ResultStatus CalculateDividers() override {
		return ResultStatus::ok;
	}
};
