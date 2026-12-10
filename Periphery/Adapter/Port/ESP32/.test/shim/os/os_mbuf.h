#pragma once
// Desktop stand-in for ESP-IDF's bt/porting/include/os/os_mbuf.h (v5.5.2): the packet buffer that NimBLE passes to the GATT
// calls. The stand-in is one flat packet: the bytes are kept in bytes, and omp_len, which OS_MBUF_PKTLEN() reads, is their
// count. An mbuf made by ble_hs_mbuf_from_flat() is a heap object: the call that takes it frees it.
#include <cstdint>
#include <vector>


struct os_mbuf {
	uint16_t omp_len = 0;
	std::vector<uint8_t> bytes;
};


#define OS_MBUF_PKTLEN(__om) ((__om)->omp_len)


// Appends a copy of the bytes, as the real call copies them into the packet.
inline int os_mbuf_append(struct os_mbuf *om, const void *data, uint16_t len) {
	const uint8_t *source = static_cast<const uint8_t *>(data);
	om->bytes.insert(om->bytes.end(), source, source + len);
	om->omp_len = static_cast<uint16_t>(om->bytes.size());
	return 0;
}
