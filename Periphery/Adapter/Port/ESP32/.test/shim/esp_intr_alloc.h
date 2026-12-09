#pragma once
// Desktop stand-in for the interrupt allocator of ESP-IDF 5.5.2 (components/esp_hw_support/include/esp_intr_alloc.h): the call
// and the flag the USB device adapter uses. The calls record what they act on and fail once when espStubFailCall names them.
// The handler the adapter registers is kept, so a test can run the interrupt the way the vector does.


#include <esp_err.h>
#include <esp_stub.h>


// The flag values of esp_intr_alloc.h:43.
#define ESP_INTR_FLAG_INTRDISABLED (1 << 11)


typedef void (*intr_handler_t)(void* arg);
typedef struct intr_handle_data_t* intr_handle_t;


// The last allocation: the source, the flags, the handler and its argument, and the handle returned.
inline int espIntrLastSource = -1;
inline int espIntrLastFlags = 0;
inline intr_handler_t espIntrLastHandler = nullptr;
inline void* espIntrLastArg = nullptr;
inline intr_handle_t espIntrLastCreated = nullptr;
inline intr_handle_t espIntrLastEnabled = nullptr;
inline intr_handle_t espIntrLastFreed = nullptr;

// A stand-in object whose address is the handle.
inline int espIntrObject = 0;


inline esp_err_t esp_intr_alloc(int source, int flags, intr_handler_t handler, void* arg, intr_handle_t* retHandle) {
	EspStubLog("esp_intr_alloc");
	espIntrLastSource = source;
	espIntrLastFlags = flags;
	espIntrLastHandler = handler;
	espIntrLastArg = arg;
	if (EspStubFails("esp_intr_alloc")) {
		*retHandle = nullptr;
		return ESP_FAIL;
	}

	*retHandle = reinterpret_cast<intr_handle_t>(&espIntrObject);
	espIntrLastCreated = *retHandle;
	return ESP_OK;
}


inline esp_err_t esp_intr_enable(intr_handle_t handle) {
	EspStubLog("esp_intr_enable");
	espIntrLastEnabled = handle;
	return ESP_OK;
}


inline esp_err_t esp_intr_free(intr_handle_t handle) {
	EspStubLog("esp_intr_free");
	if (EspStubFails("esp_intr_free")) {
		return ESP_FAIL;
	}

	espIntrLastFreed = handle;
	return ESP_OK;
}
