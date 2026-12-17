#pragma once
#include "sdkconfig.h"

#define VHAL_ESP32
#define VHAL_ESP32_USB_DEVICE
#define VHAL_ESP32_SDMMC

#define VHAL_RTOS
#define VHAL_RTOS_FREERTOS

// No VHAL console: ESP-IDF owns the USB Serial/JTAG console, and the demo prints its status with printf().

#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_CLIENT
	// The Wi-Fi radio is the coprocessor's, reached through esp_wifi_remote (see Platform.h).
	#define VHAL_ESP32_WIFI
	#define VHAL_ESP32_SOCKET
#endif
