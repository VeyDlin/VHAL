#pragma once

#define VHAL_RUNTIME

#define VHAL_NORDIC
#define VHAL_NORDIC_NRF52
#define VHAL_NORDIC_NRF52_SPI

// The console is System::console, which the status thread routes to RTT channel 0.
#define VHAL_SYSTEM_CONSOLE

#define VHAL_RTOS
#define VHAL_RTOS_FREERTOS
#define VHAL_RTOS_EVENT
#define VHAL_RTOS_MUTEX
#define VHAL_RTOS_CRITICAL_SECTION
