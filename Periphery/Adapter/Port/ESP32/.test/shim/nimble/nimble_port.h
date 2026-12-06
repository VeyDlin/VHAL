#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/porting/nimble/include/nimble/nimble_port.h (v5.5.2): the controller and host
// life cycle that the BLE adapter drives. Every call is logged in espStubCallLog. The controller is up between a successful
// nimble_port_init() and nimble_port_deinit(), and nimble_port_deinit() refuses with ESP_ERR_INVALID_STATE while it is down,
// as esp_bt_controller_disable() does. nimble_port_run() returns only once nimble_port_stop() was called: the real one returns
// after the stop event is serviced, and a call before that would block for ever, so the stand-in aborts instead. The host task
// itself is driven by the test: nimble_port_freertos_init() stores it in bleStubHostTask, and the test calls it when the host
// should leave. A failing call is named in espStubFailCall, as in esp_stub.h.
#include "esp_err.h"
#include "esp_stub.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>


// The state of the stand-in controller and host task.
inline bool bleStubControllerUp = false;
inline bool bleStubStopCalled = false;
inline TaskFunction_t bleStubHostTask = nullptr;

// Whether the host reports sync as soon as its task is created, as a working radio does.
inline bool bleStubSyncOnStart = true;


esp_err_t nimble_port_init(void);
esp_err_t nimble_port_deinit(void);
void nimble_port_run(void);
int nimble_port_stop(void);


inline esp_err_t nimble_port_init(void) {
	EspStubLog("nimble_port_init");
	if (EspStubFails("nimble_port_init")) {
		return ESP_FAIL;
	}

	bleStubControllerUp = true;
	return ESP_OK;
}


inline esp_err_t nimble_port_deinit(void) {
	EspStubLog("nimble_port_deinit");
	if (!bleStubControllerUp) {
		return ESP_ERR_INVALID_STATE;
	}

	bleStubControllerUp = false;
	return ESP_OK;
}


inline void nimble_port_run(void) {
	EspStubLog("nimble_port_run");
	if (!bleStubStopCalled) {
		std::fprintf(stderr, "nimble_port_run called before nimble_port_stop: the real task would not return\n");
		std::abort();
	}
}


inline int nimble_port_stop(void) {
	EspStubLog("nimble_port_stop");
	if (EspStubFails("nimble_port_stop")) {
		return BLE_HS_EUNKNOWN;
	}

	bleStubStopCalled = true;
	return 0;
}
