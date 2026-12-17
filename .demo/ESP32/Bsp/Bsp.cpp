#include "Bsp.h"
#include <esp_timer.h>
#include <soc/uart_pins.h>


AUart Bsp::consoleSerial = { UART_NUM_0, U0TXD_GPIO_NUM, U0RXD_GPIO_NUM }; // UART0 on the chip's default pins
AIwdg Bsp::mcuWatchDog;                            // ESP-IDF task watchdog (TWDT)
AGpio Bsp::ledPin = { 4, false };                  // External LED, active high


void Bsp::InitSystemTick(uint32 ms) {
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


void Bsp::InitIO() {
	ledPin.Reset().SetParameters({ AGpio::Mode::Output });
}
