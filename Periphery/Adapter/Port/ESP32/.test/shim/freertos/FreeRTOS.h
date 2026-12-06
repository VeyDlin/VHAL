#pragma once
// Desktop stand-in for the FreeRTOS types and macros that the ESP-IDF SPI master header needs. The host model runs on one
// thread and never blocks, so a tick is a millisecond and portMAX_DELAY is the largest tick count.
#include <cstdint>


// The core count of the ESP32-P4 and ESP32-S3 targets (configNUMBER_OF_CORES in the dual-core FreeRTOS configuration).
#define portNUM_PROCESSORS 2


typedef uint32_t TickType_t;
typedef long BaseType_t;


#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1


#define portMAX_DELAY (static_cast<TickType_t>(0xFFFFFFFFu))
#define pdMS_TO_TICKS(milliseconds) (static_cast<TickType_t>(milliseconds))
