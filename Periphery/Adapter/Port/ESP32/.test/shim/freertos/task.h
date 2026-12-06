#pragma once
// Desktop stand-in for the FreeRTOS task handle that the task watchdog API takes. The host runs one thread, and a test sets the
// task that is running with freertosCurrentTask, so a test can subscribe one task and release it from another.
#include "FreeRTOS.h"


typedef void *TaskHandle_t;


inline TaskHandle_t freertosCurrentTask = nullptr;


inline TaskHandle_t xTaskGetCurrentTaskHandle(void) {
	return freertosCurrentTask;
}
