#pragma once
#include "sdkconfig.h"

#define VHAL_ESP32
#define VHAL_ESP32_UART
#define VHAL_ESP32_IWDG

#define VHAL_RTOS
#define VHAL_RTOS_FREERTOS

#define VHAL_SYSTEM_CONSOLE

#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_SERVER
	#define VHAL_ESP32_WIFI
	#define VHAL_ESP32_SOCKET
#endif

#ifdef CONFIG_VHAL_DEMO_PARTITION_STORE
	#define VHAL_ESP32_PARTITION
#endif
