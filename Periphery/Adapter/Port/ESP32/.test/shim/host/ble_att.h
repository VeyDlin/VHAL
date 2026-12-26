#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_att.h (v5.5.2): the ATT error codes and the
// attribute length limit that the BLE adapter uses, and the MTU query. Values match the header.
#include <cstdint>


#define BLE_ATT_F_READ 0x01
#define BLE_ATT_F_WRITE 0x02
#define BLE_ATT_F_READ_ENC 0x04
#define BLE_ATT_F_READ_AUTHEN 0x08
#define BLE_ATT_F_WRITE_ENC 0x20
#define BLE_ATT_F_WRITE_AUTHEN 0x40

#define BLE_ATT_ERR_READ_NOT_PERMITTED 0x02
#define BLE_ATT_ERR_WRITE_NOT_PERMITTED 0x03
#define BLE_ATT_ERR_INSUFFICIENT_AUTHEN 0x05
#define BLE_ATT_ERR_INVALID_OFFSET 0x07
#define BLE_ATT_ERR_ATTR_NOT_FOUND 0x0a
#define BLE_ATT_ERR_ATTR_NOT_LONG 0x0b
#define BLE_ATT_ERR_INSUFFICIENT_AUTHOR 0x08
#define BLE_ATT_ERR_INSUFFICIENT_ENC 0x0f
#define BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN 0x0d
#define BLE_ATT_ERR_UNLIKELY 0x0e
#define BLE_ATT_ERR_INSUFFICIENT_RES 0x11
#define BLE_ATT_ATTR_MAX_LEN 512


// Returns 0 when the connection has no MTU, which the adapter reports as noConnection.
inline uint16_t ble_att_mtu(uint16_t conn_handle) {
	(void)conn_handle;
	return 0;
}
