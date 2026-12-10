#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/host/include/host/ble_gatt.h (v5.5.2): the service and
// characteristic definitions that the BLE adapter fills in for NimBLE, the access context and the characteristic flags, and
// the GATT server calls. Registration and the notify and indicate calls are logged in espStubCallLog. The stand-in holds
// the table, so ble_gatts_add_svcs() fails with ENOMEM only when espStubFailCall names it. A notify or indicate call takes
// ownership of the mbuf and frees it, as NimBLE does.
#include "esp_stub.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "os/os_mbuf.h"
#include <cstdint>
#include <vector>


#define BLE_GATT_ACCESS_OP_READ_CHR 0
#define BLE_GATT_ACCESS_OP_WRITE_CHR 1
#define BLE_GATT_ACCESS_OP_READ_DSC 2
#define BLE_GATT_ACCESS_OP_WRITE_DSC 3

#define BLE_GATT_CHR_F_READ 0x00000002
#define BLE_GATT_CHR_F_WRITE_NO_RSP 0x00000004
#define BLE_GATT_CHR_F_WRITE 0x00000008
#define BLE_GATT_CHR_F_NOTIFY 0x00000010
#define BLE_GATT_CHR_F_INDICATE 0x00000020
#define BLE_GATT_CHR_F_READ_ENC 0x00000200
#define BLE_GATT_CHR_F_READ_AUTHEN 0x00000400
#define BLE_GATT_CHR_F_WRITE_ENC 0x00001000
#define BLE_GATT_CHR_F_WRITE_AUTHEN 0x00002000

#define BLE_GATT_SVC_TYPE_PRIMARY 1


struct ble_gatt_svc_def;
struct ble_gatt_chr_def;
struct ble_gatt_dsc_def;
struct ble_gatt_cpfd;


typedef uint32_t ble_gatt_chr_flags;


struct ble_gatt_access_ctxt {
	uint8_t op;
	struct os_mbuf *om;
};


typedef int ble_gatt_access_fn(uint16_t conn_handle, uint16_t attr_handle, struct ble_gatt_access_ctxt *ctxt, void *arg);


struct ble_gatt_svc_def {
	uint8_t type;
	const ble_uuid_t *uuid;
	const struct ble_gatt_svc_def **includes;
	const struct ble_gatt_chr_def *characteristics;
};


struct ble_gatt_chr_def {
	const ble_uuid_t *uuid;
	ble_gatt_access_fn *access_cb;
	void *arg;
	struct ble_gatt_dsc_def *descriptors;
	ble_gatt_chr_flags flags;
	uint8_t min_key_size;
	uint16_t *val_handle;
	struct ble_gatt_cpfd *cpfd;
};


struct ble_gatt_dsc_def {
	const ble_uuid_t *uuid;
	uint8_t att_flags;
	uint8_t min_key_size;
	ble_gatt_access_fn *access_cb;
	void *arg;
};


// The characteristics and descriptors that ble_gatts_add_svcs() registered, in table order. The uuid pointers and the entries
// point into the table of the application, so they are valid while that table lives. The tests read them back, and call the
// access callbacks as a remote peer would.
struct BleStubCharacteristic {
	const ble_uuid_t *uuid;
	ble_gatt_chr_flags flags;
	ble_gatt_access_fn *accessCb;
	void *arg;
};


struct BleStubDescriptor {
	const ble_uuid_t *uuid;
	uint8_t attFlags;
	ble_gatt_access_fn *accessCb;
	void *arg;
	const ble_gatt_chr_def *characteristic;
};


inline std::vector<BleStubCharacteristic> bleStubCharacteristics;
inline std::vector<BleStubDescriptor> bleStubDescriptors;


// NimBLE counts the table before it registers it, so the records of an earlier table are dropped here.
inline int ble_gatts_count_cfg(const struct ble_gatt_svc_def *defs) {
	(void)defs;
	EspStubLog("ble_gatts_count_cfg");
	bleStubCharacteristics.clear();
	bleStubDescriptors.clear();
	return 0;
}


// Walks the tables as NimBLE does: a service list ends with type 0, and a characteristic or descriptor list ends with a NULL uuid.
// A characteristic without descriptors has a NULL descriptor pointer.
inline int ble_gatts_add_svcs(const struct ble_gatt_svc_def *svcs) {
	EspStubLog("ble_gatts_add_svcs");
	if (EspStubFails("ble_gatts_add_svcs")) {
		return BLE_HS_ENOMEM;
	}

	for (const ble_gatt_svc_def *service = svcs; service->type != 0; service++) {
		if (service->characteristics == nullptr) {
			continue;
		}

		for (const ble_gatt_chr_def *characteristic = service->characteristics; characteristic->uuid != nullptr; characteristic++) {
			bleStubCharacteristics.push_back({ characteristic->uuid, characteristic->flags, characteristic->access_cb, characteristic->arg });
			if (characteristic->descriptors == nullptr) {
				continue;
			}

			for (const ble_gatt_dsc_def *descriptor = characteristic->descriptors; descriptor->uuid != nullptr; descriptor++) {
				bleStubDescriptors.push_back({ descriptor->uuid, descriptor->att_flags, descriptor->access_cb, descriptor->arg, characteristic });
			}
		}
	}

	return 0;
}


inline int ble_gatts_notify_custom(uint16_t conn_handle, uint16_t att_handle, struct os_mbuf *om) {
	(void)conn_handle;
	(void)att_handle;
	EspStubLog("ble_gatts_notify_custom");
	delete om;
	return 0;
}


inline int ble_gatts_indicate_custom(uint16_t conn_handle, uint16_t chr_val_handle, struct os_mbuf *om) {
	(void)conn_handle;
	(void)chr_val_handle;
	EspStubLog("ble_gatts_indicate_custom");
	delete om;
	return 0;
}
