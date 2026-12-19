#pragma once
// Desktop stand-in for the FreeRTOS task handle that the task watchdog API takes. A test sets the task that is running with
// freertosCurrentTask, so a test can subscribe one task and release it from another. The variable is per thread, so a test that starts
// a thread for a task sets that thread's task.
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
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


// The calls the stand-ins record in order: the task calls here, and the driver calls of uart.h. A test reads it to check the order
// in which an adapter releases its objects.
inline std::vector<std::string> freertosCallLog;


// Task handles created by xTaskCreate(), and the ids that give each a distinct address. The code and the argument of each task are kept at its
// index, so a test can run the task's code on a thread of its own.
inline int freertosTaskIds[8] = {};
inline int freertosTaskCount = 0;
inline TaskFunction_t freertosTaskCodes[8] = {};
inline void *freertosTaskArguments[8] = {};
inline std::vector<TaskHandle_t> freertosLiveTasks;


inline BaseType_t xTaskCreate(TaskFunction_t taskCode, const char *name, uint32_t stackDepth, void *argument, UBaseType_t priority, TaskHandle_t *created) {
	(void)name;
	(void)stackDepth;
	(void)priority;
	freertosCallLog.push_back("xTaskCreate");
	if (freertosTaskCount >= 8) {
		return pdFALSE;
	}
	freertosTaskCodes[freertosTaskCount] = taskCode;
	freertosTaskArguments[freertosTaskCount] = argument;
	TaskHandle_t task = &freertosTaskIds[freertosTaskCount];
	freertosTaskCount++;
	freertosLiveTasks.push_back(task);
	*created = task;
	return pdTRUE;
}


// Task notifications, as the counts of xTaskNotifyGive and ulTaskNotifyTake. A notification is kept per task, and a take waits on the
// calling thread's task. The tick is a millisecond, as the rest of this shim.
inline std::mutex freertosNotifyLock;
inline std::condition_variable freertosNotifyChanged;
inline std::map<TaskHandle_t, uint32_t> freertosNotifyCounts;


inline BaseType_t xTaskNotifyGive(TaskHandle_t task) {
	{
		std::lock_guard<std::mutex> guard(freertosNotifyLock);
		freertosNotifyCounts[task]++;
	}
	freertosNotifyChanged.notify_all();
	return pdPASS;
}


// Waits until the calling task has a notification, or ticksToWait milliseconds pass (portMAX_DELAY waits without a limit). The count
// is returned as it was: cleared when clearCountOnExit is set, otherwise decremented by one. A wait that times out returns 0.
inline uint32_t ulTaskNotifyTake(BaseType_t clearCountOnExit, TickType_t ticksToWait) {
	TaskHandle_t task = freertosCurrentTask;
	std::unique_lock<std::mutex> lock(freertosNotifyLock);
	auto hasNotification = [task]() -> bool {
		return freertosNotifyCounts[task] > 0;
	};
	if (ticksToWait == portMAX_DELAY) {
		freertosNotifyChanged.wait(lock, hasNotification);
	} else {
		freertosNotifyChanged.wait_for(lock, std::chrono::milliseconds(ticksToWait), hasNotification);
	}

	uint32_t count = freertosNotifyCounts[task];
	if (clearCountOnExit != pdFALSE) {
		freertosNotifyCounts[task] = 0;
	} else if (count > 0) {
		freertosNotifyCounts[task] = count - 1;
	}
	return count;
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
