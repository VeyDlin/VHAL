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
#define BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC 0x00008000
#define BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN 0x00010000

#define BLE_GATT_SVC_TYPE_PRIMARY 1

#define BLE_GATT_CHR_PROP_READ 0x02
#define BLE_GATT_CHR_PROP_WRITE_NO_RSP 0x04
#define BLE_GATT_CHR_PROP_WRITE 0x08
#define BLE_GATT_CHR_PROP_NOTIFY 0x10
#define BLE_GATT_CHR_PROP_INDICATE 0x20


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


// The GATT client records of the NimBLE client calls, with the same fields as ble_gatt.h.
struct ble_gatt_error {
	uint16_t status;
	uint16_t att_handle;
};


struct ble_gatt_svc {
	uint16_t start_handle;
	uint16_t end_handle;
	ble_uuid_any_t uuid;
};


struct ble_gatt_attr {
	uint16_t handle;
	uint16_t offset;
	struct os_mbuf *om;
};


struct ble_gatt_chr {
	uint16_t def_handle;
	uint16_t val_handle;
	uint8_t properties;
	ble_uuid_any_t uuid;
};


struct ble_gatt_dsc {
	uint16_t handle;
	ble_uuid_any_t uuid;
};


typedef int ble_gatt_disc_svc_fn(uint16_t conn_handle, const struct ble_gatt_error *error, const struct ble_gatt_svc *service, void *arg);
typedef int ble_gatt_chr_fn(uint16_t conn_handle, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg);
typedef int ble_gatt_dsc_fn(uint16_t conn_handle, const struct ble_gatt_error *error, uint16_t chr_val_handle, const struct ble_gatt_dsc *dsc, void *arg);
typedef int ble_gatt_attr_fn(uint16_t conn_handle, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg);


// The last GATT client procedure that the adapter started: its name, connection, the handle or range it names, the UUID of a
// service search, the value of a write, and the callback with its argument. A test plays the peer by calling the callback.
struct BleStubProcedure {
	const char *name = nullptr;
	uint16_t connection = 0;
	uint16_t startHandle = 0;
	uint16_t endHandle = 0;
	ble_uuid_any_t uuid = {};
	std::vector<uint8_t> value;
	ble_gatt_disc_svc_fn *discoverServiceCallback = nullptr;
	ble_gatt_chr_fn *discoverCharacteristicCallback = nullptr;
	ble_gatt_dsc_fn *discoverDescriptorCallback = nullptr;
	ble_gatt_attr_fn *attributeCallback = nullptr;
	void *callbackArgument = nullptr;
};


inline BleStubProcedure bleStubProcedure;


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


// The GATT client calls. Each one records the procedure in bleStubProcedure and logs its name. A failure named in espStubFailCall
// returns ENOMEM, as the stack does when it cannot start the procedure. The write calls copy the value, as the flat calls do.
//
// The calls that keep cb_arg are not inlined, like the library functions they stand for: inlined, GCC 16 sees the test's local
// adapter kept in a global and refuses the build with -Werror=dangling-pointer.
[[gnu::noinline]] inline int ble_gattc_disc_all_svcs(uint16_t conn_handle, ble_gatt_disc_svc_fn *cb, void *cb_arg) {
	bleStubProcedure = BleStubProcedure();
	bleStubProcedure.name = "ble_gattc_disc_all_svcs";
	bleStubProcedure.connection = conn_handle;
	bleStubProcedure.discoverServiceCallback = cb;
	bleStubProcedure.callbackArgument = cb_arg;
	EspStubLog("ble_gattc_disc_all_svcs");
	return EspStubFails("ble_gattc_disc_all_svcs") ? BLE_HS_ENOMEM : 0;
}


[[gnu::noinline]] inline int ble_gattc_disc_svc_by_uuid(uint16_t conn_handle, const ble_uuid_t *uuid, ble_gatt_disc_svc_fn *cb, void *cb_arg) {
	bleStubProcedure = BleStubProcedure();
	bleStubProcedure.name = "ble_gattc_disc_svc_by_uuid";
	bleStubProcedure.connection = conn_handle;
	bleStubProcedure.uuid = *reinterpret_cast<const ble_uuid_any_t *>(uuid);
	bleStubProcedure.discoverServiceCallback = cb;
	bleStubProcedure.callbackArgument = cb_arg;
	EspStubLog("ble_gattc_disc_svc_by_uuid");
	return EspStubFails("ble_gattc_disc_svc_by_uuid") ? BLE_HS_ENOMEM : 0;
}


[[gnu::noinline]] inline int ble_gattc_disc_all_chrs(uint16_t conn_handle, uint16_t start_handle, uint16_t end_handle, ble_gatt_chr_fn *cb, void *cb_arg) {
	bleStubProcedure = BleStubProcedure();
	bleStubProcedure.name = "ble_gattc_disc_all_chrs";
	bleStubProcedure.connection = conn_handle;
	bleStubProcedure.startHandle = start_handle;
	bleStubProcedure.endHandle = end_handle;
	bleStubProcedure.discoverCharacteristicCallback = cb;
	bleStubProcedure.callbackArgument = cb_arg;
	EspStubLog("ble_gattc_disc_all_chrs");
	return EspStubFails("ble_gattc_disc_all_chrs") ? BLE_HS_ENOMEM : 0;
}


[[gnu::noinline]] inline int ble_gattc_disc_all_dscs(uint16_t conn_handle, uint16_t start_handle, uint16_t end_handle, ble_gatt_dsc_fn *cb, void *cb_arg) {
	bleStubProcedure = BleStubProcedure();
	bleStubProcedure.name = "ble_gattc_disc_all_dscs";
	bleStubProcedure.connection = conn_handle;
	bleStubProcedure.startHandle = start_handle;
	bleStubProcedure.endHandle = end_handle;
	bleStubProcedure.discoverDescriptorCallback = cb;
	bleStubProcedure.callbackArgument = cb_arg;
	EspStubLog("ble_gattc_disc_all_dscs");
	return EspStubFails("ble_gattc_disc_all_dscs") ? BLE_HS_ENOMEM : 0;
}


// A long read calls back with each part of the value, and then once with BLE_HS_EDONE and no attribute.
[[gnu::noinline]] inline int ble_gattc_read_long(uint16_t conn_handle, uint16_t handle, uint16_t offset, ble_gatt_attr_fn *cb, void *cb_arg) {
	(void)offset;
	bleStubProcedure = BleStubProcedure();
	bleStubProcedure.name = "ble_gattc_read_long";
	bleStubProcedure.connection = conn_handle;
	bleStubProcedure.startHandle = handle;
	bleStubProcedure.attributeCallback = cb;
	bleStubProcedure.callbackArgument = cb_arg;
	EspStubLog("ble_gattc_read_long");
	return EspStubFails("ble_gattc_read_long") ? BLE_HS_ENOMEM : 0;
}


[[gnu::noinline]] inline int ble_gattc_write_flat(uint16_t conn_handle, uint16_t attr_handle, const void *data, uint16_t data_len, ble_gatt_attr_fn *cb, void *cb_arg) {
	bleStubProcedure = BleStubProcedure();
	bleStubProcedure.name = "ble_gattc_write_flat";
	bleStubProcedure.connection = conn_handle;
	bleStubProcedure.startHandle = attr_handle;
	const uint8_t *bytes = static_cast<const uint8_t *>(data);
	bleStubProcedure.value.assign(bytes, bytes + data_len);
	bleStubProcedure.attributeCallback = cb;
	bleStubProcedure.callbackArgument = cb_arg;
	EspStubLog("ble_gattc_write_flat");
	return EspStubFails("ble_gattc_write_flat") ? BLE_HS_ENOMEM : 0;
}


inline int ble_gattc_write_no_rsp_flat(uint16_t conn_handle, uint16_t attr_handle, const void *data, uint16_t data_len) {
	bleStubProcedure = BleStubProcedure();
	bleStubProcedure.name = "ble_gattc_write_no_rsp_flat";
	bleStubProcedure.connection = conn_handle;
	bleStubProcedure.startHandle = attr_handle;
	const uint8_t *bytes = static_cast<const uint8_t *>(data);
	bleStubProcedure.value.assign(bytes, bytes + data_len);
	EspStubLog("ble_gattc_write_no_rsp_flat");
	return EspStubFails("ble_gattc_write_no_rsp_flat") ? BLE_HS_ENOMEM : 0;
}
