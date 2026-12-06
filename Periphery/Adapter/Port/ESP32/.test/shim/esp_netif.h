#pragma once
// Desktop stand-in for ESP-IDF's esp_netif/include/esp_netif.h (v5.5.2): esp_netif_deinit(), which the socket adapter probes
// to tell whether the TCP/IP stack is up. The probe has no side effect, so the stub logs nothing: it returns
// ESP_ERR_NOT_SUPPORTED while socketStubRegistry.stackStarted is true, and ESP_ERR_INVALID_STATE otherwise.
#include "esp_err.h"
#include <lwip/sockets.h>


inline esp_err_t esp_netif_deinit(void) {
	return socketStubRegistry.stackStarted ? ESP_ERR_NOT_SUPPORTED : ESP_ERR_INVALID_STATE;
}
