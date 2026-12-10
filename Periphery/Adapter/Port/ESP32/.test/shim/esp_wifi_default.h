#pragma once
// Desktop stand-in for ESP-IDF's esp_wifi/include/esp_wifi_default.h (v5.5.2): the default station and access-point netifs. Each
// create returns a new netif. esp_netif_destroy_default_wifi() logs the netif it destroys, with its id, and frees it.
#include "esp_netif.h"
#include "esp_stub.h"
#include <string>


inline esp_netif_t *esp_netif_create_default_wifi_sta(void) {
	esp_netif_t *netif = new esp_netif_t();
	espNetifLastId++;
	netif->id = espNetifLastId;
	espNetifLiveCount++;
	return netif;
}


// Returns nullptr once when espStubFailCall names "esp_netif_create_default_wifi_ap". Each successful create is counted in
// espNetifApCreateCount.
inline esp_netif_t *esp_netif_create_default_wifi_ap(void) {
	if (EspStubFails("esp_netif_create_default_wifi_ap")) {
		return nullptr;
	}

	esp_netif_t *netif = new esp_netif_t();
	espNetifLastId++;
	netif->id = espNetifLastId;
	espNetifLiveCount++;
	espNetifApCreateCount++;
	return netif;
}


inline void esp_netif_destroy_default_wifi(void *esp_netif) {
	if (esp_netif == nullptr) {
		return;
	}

	esp_netif_t *netif = static_cast<esp_netif_t *>(esp_netif);
	EspStubLog("esp_netif_destroy_default_wifi:" + std::to_string(netif->id));
	espNetifLiveCount--;
	delete netif;
}
