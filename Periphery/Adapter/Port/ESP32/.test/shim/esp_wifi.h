#pragma once
// Desktop stand-in for ESP-IDF's esp_wifi/include/esp_wifi.h and esp_wifi_types.h (v5.5.2): the driver calls, types and event ids
// that the Wi-Fi adapter uses. The driver state is in wifiStubDriver. esp_wifi_init() and esp_wifi_deinit() set and clear
// initialized, esp_wifi_start() and esp_wifi_stop() set and clear started, and esp_wifi_deinit() refuses with
// ESP_ERR_WIFI_NOT_STOPPED while started, as wifi_init.c does. A second esp_wifi_init() returns ESP_OK and changes nothing,
// as wifi_init.c:343-344 does. Only the calls that change the driver are logged. A failing call is named in espStubFailCall.
#include "esp_err.h"
#include "esp_event.h"
#include "esp_stub.h"
#include "esp_wifi_default.h"
#include <cstdint>
#include <string>


#define ESP_ERR_WIFI_BASE 0x3000
#define ESP_ERR_WIFI_NOT_INIT (ESP_ERR_WIFI_BASE + 1)
#define ESP_ERR_WIFI_NOT_STARTED (ESP_ERR_WIFI_BASE + 2)
#define ESP_ERR_WIFI_NOT_STOPPED (ESP_ERR_WIFI_BASE + 3)
#define ESP_ERR_WIFI_INIT_STATE (ESP_ERR_WIFI_BASE + 19)


#define WIFI_REASON_AUTH_EXPIRE 2
#define WIFI_REASON_ASSOC_LEAVE 8
#define WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT 15
#define WIFI_REASON_BEACON_TIMEOUT 200
#define WIFI_REASON_NO_AP_FOUND 201
#define WIFI_REASON_AUTH_FAIL 202
#define WIFI_REASON_HANDSHAKE_TIMEOUT 204


inline esp_event_base_t WIFI_EVENT = "WIFI_EVENT";


enum wifi_event_t {
	WIFI_EVENT_STA_CONNECTED,
	WIFI_EVENT_STA_DISCONNECTED,
	WIFI_EVENT_AP_START,
	WIFI_EVENT_AP_STOP,
	WIFI_EVENT_AP_STACONNECTED,
	WIFI_EVENT_AP_STADISCONNECTED,
};


enum wifi_interface_t {
	WIFI_IF_STA,
	WIFI_IF_AP,
};


enum wifi_mode_t {
	WIFI_MODE_NULL,
	WIFI_MODE_STA,
	WIFI_MODE_AP,
	WIFI_MODE_APSTA,
};


enum wifi_storage_t {
	WIFI_STORAGE_FLASH,
	WIFI_STORAGE_RAM,
};


enum wifi_ps_type_t {
	WIFI_PS_NONE,
	WIFI_PS_MIN_MODEM,
	WIFI_PS_MAX_MODEM,
};


enum wifi_auth_mode_t {
	WIFI_AUTH_OPEN,
	WIFI_AUTH_WEP,
	WIFI_AUTH_WPA_PSK,
	WIFI_AUTH_WPA2_PSK,
	WIFI_AUTH_WPA_WPA2_PSK,
	WIFI_AUTH_WPA2_ENTERPRISE,
	WIFI_AUTH_WPA3_PSK,
	WIFI_AUTH_WPA2_WPA3_PSK,
};


struct wifi_scan_threshold {
	int8_t rssi;
	wifi_auth_mode_t authmode;
};


typedef struct wifi_scan_threshold wifi_scan_threshold_t;


struct wifi_sta_config {
	uint8_t ssid[32];
	uint8_t password[64];
	wifi_scan_threshold_t threshold;
	bool bssid_set;
	uint8_t bssid[6];
};


typedef struct wifi_sta_config wifi_sta_config_t;


struct wifi_ap_config {
	uint8_t ssid[32];
	uint8_t password[64];
	uint8_t ssid_len;
	uint8_t channel;
	wifi_auth_mode_t authmode;
	uint8_t ssid_hidden;
	uint8_t max_connection;
};


typedef struct wifi_ap_config wifi_ap_config_t;


union wifi_config {
	wifi_sta_config_t sta;
	wifi_ap_config_t ap;
};


typedef union wifi_config wifi_config_t;


struct wifi_ap_record {
	uint8_t bssid[6];
	uint8_t ssid[33];
	uint8_t primary;
	int8_t rssi;
	wifi_auth_mode_t authmode;
};


typedef struct wifi_ap_record wifi_ap_record_t;


struct wifi_event_sta_disconnected {
	uint8_t ssid[32];
	uint8_t ssid_len;
	uint8_t bssid[6];
	uint8_t reason;
	int8_t rssi;
};


typedef struct wifi_event_sta_disconnected wifi_event_sta_disconnected_t;


struct wifi_init_config {
	int nvs_enable;
};


typedef struct wifi_init_config wifi_init_config_t;


#define WIFI_INIT_CONFIG_DEFAULT() { .nvs_enable = 1 }


struct WifiStubDriver {
	bool initialized = false;
	bool started = false;
};


inline WifiStubDriver wifiStubDriver;


inline esp_err_t esp_wifi_init(const wifi_init_config_t *config) {
	(void)config;
	if (wifiStubDriver.initialized) {
		return ESP_OK;
	}

	wifiStubDriver.initialized = true;
	return ESP_OK;
}


inline esp_err_t esp_wifi_deinit(void) {
	if (!wifiStubDriver.initialized) {
		return ESP_ERR_WIFI_NOT_INIT;
	}

	EspStubLog("esp_wifi_deinit");
	if (wifiStubDriver.started) {
		return ESP_ERR_WIFI_NOT_STOPPED;
	}

	if (EspStubFails("esp_wifi_deinit")) {
		return ESP_FAIL;
	}

	wifiStubDriver.initialized = false;
	return ESP_OK;
}


inline esp_err_t esp_wifi_start(void) {
	EspStubLog("esp_wifi_start");
	if (EspStubFails("esp_wifi_start")) {
		return ESP_FAIL;
	}

	if (!wifiStubDriver.initialized) {
		return ESP_ERR_WIFI_NOT_INIT;
	}

	wifiStubDriver.started = true;
	return ESP_OK;
}


inline esp_err_t esp_wifi_stop(void) {
	EspStubLog("esp_wifi_stop");
	if (EspStubFails("esp_wifi_stop")) {
		return ESP_FAIL;
	}

	if (!wifiStubDriver.initialized) {
		return ESP_ERR_WIFI_NOT_INIT;
	}

	wifiStubDriver.started = false;
	return ESP_OK;
}


inline esp_err_t esp_wifi_set_storage(wifi_storage_t storage) {
	(void)storage;
	return ESP_OK;
}


inline esp_err_t esp_wifi_set_mode(wifi_mode_t mode) {
	(void)mode;
	return ESP_OK;
}


inline esp_err_t esp_wifi_set_config(wifi_interface_t interface, wifi_config_t *conf) {
	(void)interface;
	(void)conf;
	return ESP_OK;
}


inline esp_err_t esp_wifi_connect(void) {
	return ESP_OK;
}


inline esp_err_t esp_wifi_disconnect(void) {
	return ESP_OK;
}


struct wifi_scan_config {
	uint8_t ssid[33];
	uint8_t bssid[6];
	uint8_t channel;
	bool show_hidden;
};


typedef struct wifi_scan_config wifi_scan_config_t;


inline esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool block) {
	(void)config;
	(void)block;
	return ESP_OK;
}


// The end of the scan list is ESP_ERR_NOT_FOUND, as the driver returns it.
inline esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t *ap_record) {
	(void)ap_record;
	return ESP_ERR_NOT_FOUND;
}


inline esp_err_t esp_wifi_clear_ap_list(void) {
	return ESP_OK;
}


inline esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap_info) {
	*ap_info = {};
	return ESP_OK;
}


inline esp_err_t esp_wifi_get_mac(wifi_interface_t ifx, uint8_t mac[6]) {
	(void)ifx;
	for (int index = 0; index < 6; index++) {
		mac[index] = 0;
	}

	return ESP_OK;
}


inline esp_err_t esp_wifi_set_ps(wifi_ps_type_t type) {
	(void)type;
	if (EspStubFails("esp_wifi_set_ps")) {
		return ESP_FAIL;
	}

	return ESP_OK;
}


inline esp_err_t esp_wifi_set_max_tx_power(int8_t power) {
	(void)power;
	return ESP_OK;
}
