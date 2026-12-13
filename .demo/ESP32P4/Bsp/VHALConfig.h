#pragma once

#define VHAL_ESP32
#define VHAL_ESP32_USB_DEVICE
#define VHAL_ESP32_SDMMC

#define VHAL_RTOS
#define VHAL_RTOS_FREERTOS

// No VHAL console: ESP-IDF owns the USB Serial/JTAG console, and the demo prints its status with printf().
