#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_gap.h (v5.5.2): the GAP event records, the
// advertising, scanning and connection calls that the BLE adapter makes, and their constants. Each call is logged in
// espStubCallLog. The advertising and scanning calls succeed, and report nothing active. A connect call keeps its callback, so a
// test plays the peer by calling bleStubGapCallback with an event, as NimBLE does.
#include "esp_stub.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "nimble/ble.h"
#include "nimble/hci_common.h"
#include "os/os_mbuf.h"
#include "sdkconfig.h"
#include <cstdint>
#include <vector>


#define BLE_GAP_EVENT_CONNECT 0
#define BLE_GAP_EVENT_DISCONNECT 1
#define BLE_GAP_EVENT_DISC 7
#define BLE_GAP_EVENT_DISC_COMPLETE 8
#define BLE_GAP_EVENT_ADV_COMPLETE 9
#define BLE_GAP_EVENT_ENC_CHANGE 10
#define BLE_GAP_EVENT_PASSKEY_ACTION 11
#define BLE_GAP_EVENT_NOTIFY_RX 12
#define BLE_GAP_EVENT_SUBSCRIBE 14
#define BLE_GAP_EVENT_MTU 15
#define BLE_GAP_EVENT_REPEAT_PAIRING 17

#define BLE_GAP_REPEAT_PAIRING_RETRY 1

#define BLE_GAP_CONN_MODE_NON 0
#define BLE_GAP_CONN_MODE_UND 2
#define BLE_GAP_DISC_MODE_GEN 2


struct ble_hs_adv_fields;
struct ble_gap_event;
struct ble_gap_conn_params;


struct ble_gap_sec_state {
	unsigned encrypted : 1;
	unsigned authenticated : 1;
	unsigned bonded : 1;
	unsigned key_size : 5;
	unsigned authorize : 1;
};


struct ble_gap_conn_desc {
	struct ble_gap_sec_state sec_state;
	ble_addr_t peer_id_addr;
	uint16_t conn_handle;
};


struct ble_gap_adv_params {
	uint8_t conn_mode;
	uint8_t disc_mode;
	uint16_t itvl_min;
	uint16_t itvl_max;
};


struct ble_gap_disc_params {
	uint16_t itvl;
	uint16_t window;
	uint8_t passive : 1;
	uint8_t filter_duplicates : 1;
};


struct ble_gap_disc_desc {
	uint8_t event_type;
	uint8_t length_data;
	ble_addr_t addr;
	int8_t rssi;
	const uint8_t *data;
};


struct ble_gap_passkey_params {
	uint8_t action;
	uint32_t numcmp;
};


struct ble_gap_repeat_pairing {
	uint16_t conn_handle;
};


struct ble_gap_event {
	uint8_t type;
	union {
		struct {
			int status;
			uint16_t conn_handle;
		} connect;
		struct {
			int reason;
			struct ble_gap_conn_desc conn;
		} disconnect;
		struct ble_gap_disc_desc disc;
		struct {
			int status;
			uint16_t conn_handle;
		} enc_change;
		struct {
			struct ble_gap_passkey_params params;
			uint16_t conn_handle;
		} passkey;
		struct {
			uint16_t conn_handle;
			uint16_t channel_id;
			uint16_t value;
		} mtu;
		struct {
			uint16_t conn_handle;
			uint16_t attr_handle;
			uint8_t reason;
			uint8_t prev_notify : 1;
			uint8_t cur_notify : 1;
			uint8_t prev_indicate : 1;
			uint8_t cur_indicate : 1;
		} subscribe;
		struct {
			struct os_mbuf *om;
			uint16_t attr_handle;
			uint16_t conn_handle;
			uint8_t indication : 1;
		} notify_rx;
		struct ble_gap_repeat_pairing repeat_pairing;
	};
};


typedef int ble_gap_event_fn(struct ble_gap_event *event, void *arg);


// The callback and argument of the last ble_gap_connect(), which the connection inherits. A test delivers the peer's events to it.
inline ble_gap_event_fn *bleStubGapCallback = nullptr;
inline void *bleStubGapArgument = nullptr;

// True from a connect call until a test ends it by clearing the flag, as the stack does when the attempt ends.
inline bool bleStubConnectActive = false;
inline ble_addr_t bleStubConnectPeer = {};
inline int32_t bleStubConnectDurationMs = 0;
inline uint8_t bleStubConnectOwnAddressType = 0;


inline int ble_gap_adv_set_fields(const struct ble_hs_adv_fields *rsp_fields) {
	(void)rsp_fields;
	EspStubLog("ble_gap_adv_set_fields");
	return 0;
}


inline int ble_gap_adv_rsp_set_fields(const struct ble_hs_adv_fields *rsp_fields) {
	(void)rsp_fields;
	EspStubLog("ble_gap_adv_rsp_set_fields");
	return 0;
}


// The advertising data and the scan response that the controller holds. Each call replaces the bytes of its own.
inline std::vector<uint8_t> bleStubAdvertisingData;
inline std::vector<uint8_t> bleStubScanResponseData;


// Raw data is copied as given. Like NimBLE, a NULL buffer with a length, or a length above the 31 bytes of the legacy PDU, is refused.
inline int ble_gap_adv_set_data(const uint8_t *data, int data_len) {
	EspStubLog("ble_gap_adv_set_data");
	if ((data == nullptr && data_len != 0) || data_len > BLE_HCI_MAX_ADV_DATA_LEN) {
		return BLE_ERR_INV_HCI_CMD_PARMS;
	}

	bleStubAdvertisingData.assign(data, data + data_len);
	return 0;
}


inline int ble_gap_adv_rsp_set_data(const uint8_t *data, int data_len) {
	EspStubLog("ble_gap_adv_rsp_set_data");
	if ((data == nullptr && data_len != 0) || data_len > BLE_HCI_MAX_SCAN_RSP_DATA_LEN) {
		return BLE_HS_EINVAL;
	}

	bleStubScanResponseData.assign(data, data + data_len);
	return 0;
}


inline int ble_gap_adv_start(uint8_t own_addr_type, const ble_addr_t *direct_addr, int32_t duration_ms, const struct ble_gap_adv_params *adv_params, ble_gap_event_fn *cb, void *cb_arg) {
	(void)own_addr_type;
	(void)direct_addr;
	(void)duration_ms;
	(void)adv_params;
	(void)cb;
	(void)cb_arg;
	EspStubLog("ble_gap_adv_start");
	return 0;
}


inline int ble_gap_adv_stop(void) {
	EspStubLog("ble_gap_adv_stop");
	return 0;
}


inline int ble_gap_adv_active(void) {
	return 0;
}


inline int ble_gap_disc(uint8_t own_addr_type, int32_t duration_ms, const struct ble_gap_disc_params *disc_params, ble_gap_event_fn *cb, void *cb_arg) {
	(void)own_addr_type;
	(void)duration_ms;
	(void)disc_params;
	(void)cb;
	(void)cb_arg;
	EspStubLog("ble_gap_disc");
	return 0;
}


inline int ble_gap_disc_cancel(void) {
	EspStubLog("ble_gap_disc_cancel");
	return 0;
}


inline int ble_gap_disc_active(void) {
	return 0;
}


inline int ble_gap_terminate(uint16_t conn_handle, uint8_t hci_reason) {
	(void)conn_handle;
	(void)hci_reason;
	EspStubLog("ble_gap_terminate");
	return 0;
}


inline int ble_gap_conn_rssi(uint16_t conn_handle, int8_t *out_rssi) {
	(void)conn_handle;
	*out_rssi = 0;
	return 0;
}


// The one connection that a test gives the stand-in. Any other handle has none, and the lookup fails with ENOTCONN.
inline struct ble_gap_conn_desc bleStubConnection = {};
inline bool bleStubConnectionExists = false;


inline int ble_gap_conn_find(uint16_t handle, struct ble_gap_conn_desc *out_desc) {
	if (!bleStubConnectionExists || bleStubConnection.conn_handle != handle) {
		return BLE_HS_ENOTCONN;
	}

	*out_desc = bleStubConnection;
	return 0;
}


// Starts a connection attempt. The stand-in holds one attempt, so a second one returns EALREADY, as NimBLE does. The attempt
// reports through cb, which is kept for the test to call.
//
// Not inlined, like the library function it stands for: inlined, GCC 16 sees the test's local adapter (cb_arg) kept in a
// global and refuses the build with -Werror=dangling-pointer.
[[gnu::noinline]] inline int ble_gap_connect(uint8_t own_addr_type, const ble_addr_t *peer_addr, int32_t duration_ms, const struct ble_gap_conn_params *params, ble_gap_event_fn *cb, void *cb_arg) {
	(void)params;
	EspStubLog("ble_gap_connect");
	if (EspStubFails("ble_gap_connect")) {
		return BLE_HS_EINVAL;
	}

	if (peer_addr == nullptr || cb == nullptr) {
		return BLE_HS_EINVAL;
	}

	if (bleStubConnectActive) {
		return BLE_HS_EALREADY;
	}

	bleStubConnectActive = true;
	bleStubConnectPeer = *peer_addr;
	bleStubConnectDurationMs = duration_ms;
	bleStubConnectOwnAddressType = own_addr_type;
	bleStubGapCallback = cb;
	bleStubGapArgument = cb_arg;
	return 0;
}


// Asks the attempt to end. The attempt ends with a BLE_GAP_EVENT_CONNECT that carries BLE_HS_EAPP, which a test delivers.
inline int ble_gap_conn_cancel(void) {
	EspStubLog("ble_gap_conn_cancel");
	return bleStubConnectActive ? 0 : BLE_HS_EALREADY;
}


// 1 while a connect procedure is in progress, 0 otherwise.
inline int ble_gap_conn_active(void) {
	return bleStubConnectActive ? 1 : 0;
}
