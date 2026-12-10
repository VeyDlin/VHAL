#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_hs_mbuf.h (v5.5.2): the conversions between
// a flat buffer and an mbuf. ble_hs_mbuf_from_flat() allocates the mbuf on the heap, and the NimBLE call that takes it frees it.
#include "os/os_mbuf.h"
#include "esp_stub.h"
#include <cstdint>
#include <cstring>


inline struct os_mbuf *ble_hs_mbuf_from_flat(const void *buf, uint16_t len) {
	EspStubLog("ble_hs_mbuf_from_flat");
	struct os_mbuf *om = new os_mbuf();
	os_mbuf_append(om, buf, len);
	return om;
}


// Copies up to max_len bytes of the packet into flat, and reports how many were copied.
inline int ble_hs_mbuf_to_flat(const struct os_mbuf *om, void *flat, uint16_t max_len, uint16_t *out_copy_len) {
	uint16_t copyLength = static_cast<uint16_t>(om->bytes.size() < max_len ? om->bytes.size() : max_len);
	if (copyLength > 0) {
		std::memcpy(flat, om->bytes.data(), copyLength);
	}

	*out_copy_len = copyLength;
	return 0;
}
