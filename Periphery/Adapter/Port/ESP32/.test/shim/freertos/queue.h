#pragma once
// Desktop stand-in for the FreeRTOS queue calls that the ESP32 UART adapter makes. The host runs one thread and never blocks, so
// a receive finds nothing and a send is accepted. The UART stand-in creates the queue handle that uart_driver_install() returns.
#include "FreeRTOS.h"


typedef void *QueueHandle_t;


inline BaseType_t xQueueSend(QueueHandle_t queue, const void *item, TickType_t ticksToWait) {
	(void)queue;
	(void)item;
	(void)ticksToWait;
	return pdTRUE;
}


inline BaseType_t xQueueReceive(QueueHandle_t queue, void *buffer, TickType_t ticksToWait) {
	(void)queue;
	(void)buffer;
	(void)ticksToWait;
	return pdFALSE;
}


inline BaseType_t xQueueReset(QueueHandle_t queue) {
	(void)queue;
	return pdPASS;
}
