#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/porting/npl/freertos/include/nimble/nimble_port_freertos.h (v5.5.2). The host
// task is not started here: nimble_port_freertos_init() stores it in bleStubHostTask, and the test runs it. As the real host
// does, the task reports sync from the sync callback when bleStubSyncOnStart is set. nimble_port_freertos_deinit() deletes the
// task in the real code, so the stand-in clears bleStubHostTask.
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"


void nimble_port_freertos_init(TaskFunction_t host_task_fn);
void nimble_port_freertos_deinit(void);


inline void nimble_port_freertos_init(TaskFunction_t host_task_fn) {
	EspStubLog("nimble_port_freertos_init");
	bleStubHostTask = host_task_fn;
	bleStubStopCalled = false;
	if (bleStubSyncOnStart && ble_hs_cfg.sync_cb != nullptr) {
		ble_hs_cfg.sync_cb();
	}
}


inline void nimble_port_freertos_deinit(void) {
	EspStubLog("nimble_port_freertos_deinit");
	bleStubHostTask = nullptr;
}
