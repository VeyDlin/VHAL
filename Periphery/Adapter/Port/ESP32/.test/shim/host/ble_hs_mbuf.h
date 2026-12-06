#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_hs_mbuf.h (v5.5.2): the conversions between
// a flat buffer and an mbuf. ble_hs_mbuf_from_flat() allocates the mbuf on the heap, and the NimBLE call that takes it frees it.
#include "os/os_mbuf.h"
#include "esp_stub.h"
#include <cstdint>


inline struct os_mbuf *ble_hs_mbuf_from_flat(const void *buf, uint16_t len) {
	(void)buf;
	EspStubLog("ble_hs_mbuf_from_flat");
	struct os_mbuf *om = new os_mbuf();
	om->omp_len = len;
	return om;
}


inline int ble_hs_mbuf_to_flat(const struct os_mbuf *om, void *flat, uint16_t max_len, uint16_t *out_copy_len) {
	(void)om;
	(void)flat;
	(void)max_len;
	*out_copy_len = 0;
	return 0;
}
