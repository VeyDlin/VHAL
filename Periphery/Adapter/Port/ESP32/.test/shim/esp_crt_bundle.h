#pragma once
// Desktop stand-in for ESP-IDF's mbedtls/esp_crt_bundle/include/esp_crt_bundle.h (v5.5.2): the bundle attach call that the
// socket adapter passes to esp-tls when no CA certificate is given.
#include "esp_err.h"
#include "lwip/sockets.h"


inline esp_err_t esp_crt_bundle_attach(void *conf) {
	(void)conf;
	SocketStubLog("esp_crt_bundle_attach");
	return ESP_OK;
}
