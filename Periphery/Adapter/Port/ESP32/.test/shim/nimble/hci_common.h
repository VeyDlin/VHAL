#pragma once
// Desktop stand-in for ESP-IDF's bt/host/nimble/nimble/nimble/include/nimble/hci_common.h (v5.5.2): the advertising report
// event types that the BLE adapter compares against, and the legacy data sizes that the advertising calls check. Values match the
// header.
#define BLE_HCI_ADV_RPT_EVTYPE_ADV_IND (0)
#define BLE_HCI_ADV_RPT_EVTYPE_DIR_IND (1)
#define BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP (4)

#define BLE_HCI_MAX_ADV_DATA_LEN (31)
#define BLE_HCI_MAX_SCAN_RSP_DATA_LEN (31)
