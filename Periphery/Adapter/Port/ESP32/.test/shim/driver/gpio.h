#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_gpio/include/driver/gpio.h (v5.5.2): the config struct, the mode, pull and interrupt
// enumerators, and the calls the GPIO adapter makes. The pin model keeps the mode, the pulls, the interrupt type and the
// handler of each pin. gpio_reset_pin() follows its documented result (gpio_reset_pin in esp_driver_gpio/src/gpio.c): the pin is
// a GPIO with its input and output disabled, the interrupt disabled, the pull-down off and the pull-up on. The model treats every
// pin as an output-capable pad, and keeps a registered handler, as the driver does. The ISR service is process-wide, so the
// registry keeps it installed across a reset. failCall names one call that fails once.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "esp_err.h"


typedef int gpio_num_t;


typedef void (*gpio_isr_t)(void *arg);


typedef enum {
	GPIO_MODE_DISABLE,
	GPIO_MODE_INPUT,
	GPIO_MODE_OUTPUT,
	GPIO_MODE_OUTPUT_OD,
	GPIO_MODE_INPUT_OUTPUT_OD,
	GPIO_MODE_INPUT_OUTPUT,
} gpio_mode_t;


typedef enum {
	GPIO_PULLUP_DISABLE = 0,
	GPIO_PULLUP_ENABLE = 1,
} gpio_pullup_t;


typedef enum {
	GPIO_PULLDOWN_DISABLE = 0,
	GPIO_PULLDOWN_ENABLE = 1,
} gpio_pulldown_t;


typedef enum {
	GPIO_INTR_DISABLE = 0,
	GPIO_INTR_POSEDGE = 1,
	GPIO_INTR_NEGEDGE = 2,
	GPIO_INTR_ANYEDGE = 3,
	GPIO_INTR_LOW_LEVEL = 4,
	GPIO_INTR_HIGH_LEVEL = 5,
	GPIO_INTR_MAX,
} gpio_int_type_t;


typedef struct {
	uint64_t pin_bit_mask;
	gpio_mode_t mode;
	gpio_pullup_t pull_up_en;
	gpio_pulldown_t pull_down_en;
	gpio_int_type_t intr_type;
} gpio_config_t;


struct GpioPinStub {
	gpio_mode_t mode = GPIO_MODE_DISABLE;
	gpio_pullup_t pullUp = GPIO_PULLUP_DISABLE;
	gpio_pulldown_t pullDown = GPIO_PULLDOWN_DISABLE;
	gpio_int_type_t interrupt = GPIO_INTR_DISABLE;
	gpio_isr_t handler = nullptr;
	void *handlerArgument = nullptr;
	int level = 0;
};


struct GpioStubRegistry {
	std::array<GpioPinStub, 64> pins = {};
	bool isrInstalled = false;
	std::vector<std::string> calls;
	std::vector<int> callPins;
	std::string failCall;
};


inline GpioStubRegistry gpioStubRegistry;


inline bool GpioStubFails(const char *name) {
	if (!gpioStubRegistry.failCall.empty() && gpioStubRegistry.failCall == name) {
		gpioStubRegistry.failCall.clear();
		return true;
	}

	return false;
}


inline void GpioStubRecord(const char *name, int pin) {
	gpioStubRegistry.calls.push_back(name);
	gpioStubRegistry.callPins.push_back(pin);
}


inline int gpio_get_level(gpio_num_t gpio_num) {
	return gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)].level;
}


inline esp_err_t gpio_set_level(gpio_num_t gpio_num, uint32_t level) {
	gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)].level = level != 0 ? 1 : 0;
	return ESP_OK;
}


inline esp_err_t gpio_config(const gpio_config_t *pGPIOConfig) {
	GpioStubRecord("gpio_config", -1);
	if (GpioStubFails("gpio_config")) {
		return ESP_FAIL;
	}
	for (std::size_t pin = 0; pin < gpioStubRegistry.pins.size(); pin++) {
		if ((pGPIOConfig->pin_bit_mask & (1ULL << pin)) == 0) {
			continue;
		}
		GpioPinStub &stub = gpioStubRegistry.pins[pin];
		stub.mode = pGPIOConfig->mode;
		stub.pullUp = pGPIOConfig->pull_up_en;
		stub.pullDown = pGPIOConfig->pull_down_en;
		stub.interrupt = pGPIOConfig->intr_type;
	}
	return ESP_OK;
}


inline esp_err_t gpio_reset_pin(gpio_num_t gpio_num) {
	GpioStubRecord("gpio_reset_pin", gpio_num);
	if (GpioStubFails("gpio_reset_pin")) {
		return ESP_FAIL;
	}
	GpioPinStub &stub = gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)];
	stub.interrupt = GPIO_INTR_DISABLE;
	stub.pullUp = GPIO_PULLUP_ENABLE;
	stub.pullDown = GPIO_PULLDOWN_DISABLE;
	stub.mode = GPIO_MODE_DISABLE;
	return ESP_OK;
}


inline esp_err_t gpio_install_isr_service(int intr_alloc_flags) {
	(void)intr_alloc_flags;
	GpioStubRecord("gpio_install_isr_service", -1);
	if (GpioStubFails("gpio_install_isr_service")) {
		return ESP_FAIL;
	}
	if (gpioStubRegistry.isrInstalled) {
		return ESP_ERR_INVALID_STATE;
	}
	gpioStubRegistry.isrInstalled = true;
	return ESP_OK;
}


inline esp_err_t gpio_isr_handler_add(gpio_num_t gpio_num, gpio_isr_t isr_handler, void *args) {
	GpioStubRecord("gpio_isr_handler_add", gpio_num);
	if (!gpioStubRegistry.isrInstalled) {
		return ESP_ERR_INVALID_STATE;
	}
	GpioPinStub &stub = gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)];
	stub.handler = isr_handler;
	stub.handlerArgument = args;
	return ESP_OK;
}


inline esp_err_t gpio_isr_handler_remove(gpio_num_t gpio_num) {
	GpioStubRecord("gpio_isr_handler_remove", gpio_num);
	if (!gpioStubRegistry.isrInstalled) {
		return ESP_ERR_INVALID_STATE;
	}
	GpioPinStub &stub = gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)];
	stub.handler = nullptr;
	stub.handlerArgument = nullptr;
	return ESP_OK;
}


inline esp_err_t gpio_set_direction(gpio_num_t gpio_num, gpio_mode_t mode) {
	gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)].mode = mode;
	return ESP_OK;
}


inline esp_err_t gpio_pullup_en(gpio_num_t gpio_num) {
	gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)].pullUp = GPIO_PULLUP_ENABLE;
	return ESP_OK;
}


inline esp_err_t gpio_pullup_dis(gpio_num_t gpio_num) {
	gpioStubRegistry.pins[static_cast<std::size_t>(gpio_num)].pullUp = GPIO_PULLUP_DISABLE;
	return ESP_OK;
}
