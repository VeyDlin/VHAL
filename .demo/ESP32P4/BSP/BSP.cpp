#include "BSP.h"
#include <esp_timer.h>


AUSBBufferDma BSP::usbAdapter;


void BSP::InitSystemTick(uint32 ms) {
	// ESP-IDF owns the FreeRTOS tick, so a periodic esp_timer drives System::TickHandler().
	static esp_timer_handle_t tickTimer = nullptr;

	esp_timer_create_args_t timerArgs = {};
	timerArgs.callback = [](void* argument) {
		System::TickHandler();
	};
	timerArgs.dispatch_method = ESP_TIMER_TASK;
	timerArgs.name = "vhal_tick";

	ESP_ERROR_CHECK(esp_timer_create(&timerArgs, &tickTimer));
	ESP_ERROR_CHECK(esp_timer_start_periodic(tickTimer, ms * 1000));
}
