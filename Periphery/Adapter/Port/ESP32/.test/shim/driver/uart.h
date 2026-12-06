#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_uart/include/driver/uart.h and hal/uart_types.h (v5.5.2): the port and config types,
// the enumerators the UART adapter uses, and the driver calls. The registry keeps which ports have a driver installed. Each
// install gives a queue handle, and uart_driver_delete() records its port in freertosCallLog, so a test can check that the
// receive task ends before its driver is deleted. Like the driver, a port with no installed driver refuses the transfers. failCall
// names one call that fails once.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"


#define UART_PIN_NO_CHANGE (-1)


typedef enum {
	UART_NUM_0 = 0,
	UART_NUM_1 = 1,
	UART_NUM_2 = 2,
	UART_NUM_MAX = 3,
} uart_port_t;


typedef enum {
	UART_SCLK_DEFAULT = 0,
} uart_sclk_t;


typedef enum {
	UART_DATA_7_BITS = 2,
	UART_DATA_8_BITS = 3,
} uart_word_length_t;


typedef enum {
	UART_PARITY_DISABLE = 0x0,
	UART_PARITY_EVEN = 0x2,
	UART_PARITY_ODD = 0x3,
} uart_parity_t;


typedef enum {
	UART_STOP_BITS_1 = 0x1,
	UART_STOP_BITS_2 = 0x3,
} uart_stop_bits_t;


typedef enum {
	UART_HW_FLOWCTRL_DISABLE = 0x0,
	UART_HW_FLOWCTRL_RTS = 0x1,
	UART_HW_FLOWCTRL_CTS = 0x2,
	UART_HW_FLOWCTRL_CTS_RTS = 0x3,
} uart_hw_flowcontrol_t;


typedef struct {
	int baud_rate;
	uart_word_length_t data_bits;
	uart_parity_t parity;
	uart_stop_bits_t stop_bits;
	uart_hw_flowcontrol_t flow_ctrl;
	uint8_t rx_flow_ctrl_thresh;
	uart_sclk_t source_clk;
} uart_config_t;


typedef enum {
	UART_DATA,
	UART_BREAK,
	UART_BUFFER_FULL,
	UART_FIFO_OVF,
	UART_FRAME_ERR,
	UART_PARITY_ERR,
} uart_event_type_t;


typedef struct {
	uart_event_type_t type;
	size_t size;
	bool timeout_flag;
} uart_event_t;


struct UartStubRegistry {
	std::array<bool, 3> installed = {};
	std::string failCall;
};


inline UartStubRegistry uartStubRegistry;


// The queue storage of each port: the handle that uart_driver_install() returns points here.
inline int uartStubQueueStorage[3] = {};


inline bool UartStubFails(const char *name) {
	if (!uartStubRegistry.failCall.empty() && uartStubRegistry.failCall == name) {
		uartStubRegistry.failCall.clear();
		return true;
	}

	return false;
}


inline bool UartStubInstalled(uart_port_t uart_num) {
	return uartStubRegistry.installed[static_cast<std::size_t>(uart_num)];
}


inline esp_err_t uart_param_config(uart_port_t uart_num, const uart_config_t *uart_config) {
	(void)uart_num;
	(void)uart_config;
	return ESP_OK;
}


inline esp_err_t uart_set_pin(uart_port_t uart_num, int tx_io_num, int rx_io_num, int rts_io_num, int cts_io_num) {
	(void)uart_num;
	(void)tx_io_num;
	(void)rx_io_num;
	(void)rts_io_num;
	(void)cts_io_num;
	return ESP_OK;
}


inline esp_err_t uart_driver_install(uart_port_t uart_num, int rx_buffer_size, int tx_buffer_size, int queue_size, QueueHandle_t *uart_queue, int intr_alloc_flags) {
	(void)rx_buffer_size;
	(void)tx_buffer_size;
	(void)queue_size;
	(void)intr_alloc_flags;
	if (UartStubFails("uart_driver_install")) {
		return ESP_FAIL;
	}
	if (UartStubInstalled(uart_num)) {
		return ESP_ERR_INVALID_STATE;
	}
	uartStubRegistry.installed[static_cast<std::size_t>(uart_num)] = true;
	*uart_queue = static_cast<QueueHandle_t>(&uartStubQueueStorage[static_cast<std::size_t>(uart_num)]);
	return ESP_OK;
}


// Like the driver, deleting a port with no driver returns ESP_OK and changes nothing.
inline esp_err_t uart_driver_delete(uart_port_t uart_num) {
	freertosCallLog.push_back("uart_driver_delete:" + std::to_string(static_cast<int>(uart_num)));
	if (UartStubFails("uart_driver_delete")) {
		return ESP_FAIL;
	}
	uartStubRegistry.installed[static_cast<std::size_t>(uart_num)] = false;
	return ESP_OK;
}


inline esp_err_t uart_wait_tx_done(uart_port_t uart_num, TickType_t ticks_to_wait) {
	(void)ticks_to_wait;
	return UartStubInstalled(uart_num) ? ESP_OK : ESP_FAIL;
}


inline int uart_write_bytes(uart_port_t uart_num, const void *src, size_t size) {
	(void)src;
	return UartStubInstalled(uart_num) ? static_cast<int>(size) : -1;
}


inline int uart_read_bytes(uart_port_t uart_num, void *buf, uint32_t length, TickType_t ticks_to_wait) {
	(void)buf;
	(void)length;
	(void)ticks_to_wait;
	return UartStubInstalled(uart_num) ? 0 : -1;
}


inline esp_err_t uart_flush_input(uart_port_t uart_num) {
	return UartStubInstalled(uart_num) ? ESP_OK : ESP_FAIL;
}
