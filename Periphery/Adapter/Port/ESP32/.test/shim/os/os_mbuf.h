#pragma once
// Desktop stand-in for ESP-IDF's bt/porting/include/os/os_mbuf.h (v5.5.2): the packet buffer that NimBLE passes to the GATT
// calls. The stand-in keeps only the packet length, in omp_len, which OS_MBUF_PKTLEN() reads. An mbuf made by
// ble_hs_mbuf_from_flat() is a heap object: the call that takes it frees it.
#include <cstdint>


struct os_mbuf {
	uint16_t omp_len;
};


#define OS_MBUF_PKTLEN(__om) ((__om)->omp_len)


// Appends without copying: the stand-in does not model the buffer's contents.
inline int os_mbuf_append(struct os_mbuf *om, const void *data, uint16_t len) {
	(void)data;
	om->omp_len = static_cast<uint16_t>(om->omp_len + len);
	return 0;
}
