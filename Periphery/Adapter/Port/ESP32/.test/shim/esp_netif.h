#pragma once
// Desktop stand-in for ESP-IDF's esp_netif/include/esp_netif.h and esp_netif_ip_addr.h (v5.5.2): the netif handle and its address
// types, the calls the Wi-Fi and socket adapters use, and the IP event base. esp_netif_deinit() is the probe the socket adapter
// uses to tell whether the TCP/IP stack is up: it returns ESP_ERR_NOT_SUPPORTED while socketStubRegistry.stackStarted is true,
// and ESP_ERR_INVALID_STATE otherwise, with no side effect. A netif is a heap object; esp_netif_destroy_default_wifi() frees it,
// and espNetifLiveCount counts the netifs not yet destroyed.
#include "esp_err.h"
#include "esp_event.h"
#include "esp_stub.h"
#include <lwip/sockets.h>
#include <cstdint>
#include <string>


typedef struct esp_ip4_addr {
	uint32_t addr;
} esp_ip4_addr_t;


typedef struct esp_netif_ip_info {
	esp_ip4_addr_t ip;
	esp_ip4_addr_t netmask;
	esp_ip4_addr_t gw;
} esp_netif_ip_info_t;


struct esp_netif {
	int id;
};


typedef struct esp_netif esp_netif_t;


enum ip_event_t {
	IP_EVENT_STA_GOT_IP,
	IP_EVENT_STA_LOST_IP,
};


inline esp_event_base_t IP_EVENT = "IP_EVENT";


inline int espNetifLiveCount = 0;
inline int espNetifLastId = 0;
inline int espNetifApCreateCount = 0;


inline esp_err_t esp_netif_init(void) {
	return ESP_OK;
}


inline esp_err_t esp_netif_deinit(void) {
	return socketStubRegistry.stackStarted ? ESP_ERR_NOT_SUPPORTED : ESP_ERR_INVALID_STATE;
}


inline esp_err_t esp_netif_set_hostname(esp_netif_t *esp_netif, const char *hostname) {
	(void)esp_netif;
	(void)hostname;
	return ESP_OK;
}


inline esp_err_t esp_netif_get_ip_info(esp_netif_t *esp_netif, esp_netif_ip_info_t *ip_info) {
	(void)esp_netif;
	*ip_info = {};
	return ESP_OK;
}
