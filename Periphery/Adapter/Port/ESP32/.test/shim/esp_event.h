#pragma once
// Desktop stand-in for ESP-IDF's esp_event/include/esp_event.h (v5.5.2): the event base and handler types, the handler instance
// registration, and the default loop. The stand-in dispatcher keeps the registered instances in espEventHandlers. Registering
// allocates an instance and unregistering frees it. EspEventFire() calls the handlers of one base, as the default loop does, and
// an unregistered handler is not called.
#include "esp_err.h"
#include "esp_stub.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>


typedef const char *esp_event_base_t;


typedef void (*esp_event_handler_t)(void *event_handler_arg, esp_event_base_t event_base, int32_t event_id, void *event_data);


#define ESP_EVENT_ANY_ID (-1)


struct esp_event_handler_instance_context {
	esp_event_base_t base;
	int32_t eventId;
	esp_event_handler_t handler;
	void *argument;
};


typedef struct esp_event_handler_instance_context *esp_event_handler_instance_t;


inline std::vector<esp_event_handler_instance_t> espEventHandlers;


inline esp_err_t esp_event_loop_create_default(void) {
	return ESP_OK;
}


inline esp_err_t esp_event_handler_instance_register(esp_event_base_t event_base, int32_t event_id, esp_event_handler_t event_handler, void *event_handler_arg, esp_event_handler_instance_t *context) {
	std::string call = std::string("esp_event_handler_instance_register:") + event_base;
	EspStubLog(call);
	if (EspStubFails(call)) {
		return ESP_FAIL;
	}

	esp_event_handler_instance_t instance = new esp_event_handler_instance_context();
	instance->base = event_base;
	instance->eventId = event_id;
	instance->handler = event_handler;
	instance->argument = event_handler_arg;
	espEventHandlers.push_back(instance);
	*context = instance;
	return ESP_OK;
}


inline esp_err_t esp_event_handler_instance_unregister(esp_event_base_t event_base, int32_t event_id, esp_event_handler_instance_t context) {
	(void)event_id;
	EspStubLog(std::string("esp_event_handler_instance_unregister:") + event_base);
	for (std::size_t index = 0; index < espEventHandlers.size(); index++) {
		if (espEventHandlers[index] == context) {
			espEventHandlers.erase(espEventHandlers.begin() + static_cast<std::ptrdiff_t>(index));
			delete context;
			return ESP_OK;
		}
	}

	return ESP_ERR_INVALID_ARG;
}


// Calls the handlers of one base and event, as the default loop does. A copy of the list is walked, so a handler may unregister.
inline void EspEventFire(esp_event_base_t event_base, int32_t event_id, void *event_data) {
	std::vector<esp_event_handler_instance_t> snapshot = espEventHandlers;
	for (esp_event_handler_instance_t instance : snapshot) {
		bool sameBase = std::string(instance->base) == std::string(event_base);
		if (sameBase && (instance->eventId == ESP_EVENT_ANY_ID || instance->eventId == event_id)) {
			instance->handler(instance->argument, event_base, event_id, event_data);
		}
	}
}
