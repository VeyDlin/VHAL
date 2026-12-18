#pragma once
// Desktop stand-in for the FreeRTOS task handle that the task watchdog API takes. A test sets the task that is running with
// freertosCurrentTask, so a test can subscribe one task and release it from another. The variable is per thread, so a test that starts
// a thread for a task sets that thread's task.
#include <cstdint>
#include <string>
#include <vector>

#include "FreeRTOS.h"


typedef void *TaskHandle_t;


typedef void (*TaskFunction_t)(void *argument);


typedef unsigned long UBaseType_t;


inline thread_local TaskHandle_t freertosCurrentTask = nullptr;


inline TaskHandle_t xTaskGetCurrentTaskHandle(void) {
	return freertosCurrentTask;
}


// The yield of a thread that waits for another task. The host has no other task to run, so a test sets the hook: the hook runs at each
// yield, and it can end the wait by throwing, since the replay the wait is for is below it on the same stack.
inline void (*freertosYieldHook)() = nullptr;


inline void taskYIELD(void) {
	if (freertosYieldHook != nullptr) {
		freertosYieldHook();
	}
}


// The calls the stand-ins record in order: the task calls here, and the driver calls of uart.h. A test reads it to check the order
// in which an adapter releases its objects.
inline std::vector<std::string> freertosCallLog;


// Task handles created by xTaskCreate(), and the ids that give each a distinct address.
inline int freertosTaskIds[8] = {};
inline int freertosTaskCount = 0;
inline std::vector<TaskHandle_t> freertosLiveTasks;


inline BaseType_t xTaskCreate(TaskFunction_t taskCode, const char *name, uint32_t stackDepth, void *argument, UBaseType_t priority, TaskHandle_t *created) {
	(void)taskCode;
	(void)name;
	(void)stackDepth;
	(void)argument;
	(void)priority;
	freertosCallLog.push_back("xTaskCreate");
	if (freertosTaskCount >= 8) {
		return pdFALSE;
	}
	TaskHandle_t task = &freertosTaskIds[freertosTaskCount];
	freertosTaskCount++;
	freertosLiveTasks.push_back(task);
	*created = task;
	return pdTRUE;
}


inline void vTaskDelete(TaskHandle_t task) {
	freertosCallLog.push_back("vTaskDelete");
	for (auto it = freertosLiveTasks.begin(); it != freertosLiveTasks.end(); ++it) {
		if (*it == task) {
			freertosLiveTasks.erase(it);
			return;
		}
	}
}
