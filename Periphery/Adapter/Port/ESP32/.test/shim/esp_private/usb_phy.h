#pragma once
// Desktop stand-in for the USB PHY API of ESP-IDF 5.5.2 (components/usb/include/esp_private/usb_phy.h, and the enums of
// components/hal/include/hal/usb_phy_types.h). It has the types and the two calls the device adapter uses, usb_new_phy() and
// usb_del_phy(). The calls record the config and the handle they act on, and fail once when espStubFailCall names them.


#include <esp_err.h>
#include <esp_stub.h>


// Only the members the adapter uses. The order of the members is not the IDF order, and the tests compare the names, not the values.
typedef enum {
	USB_PHY_TARGET_INT,
	USB_PHY_TARGET_EXT,
	USB_PHY_TARGET_UTMI,
} usb_phy_target_t;


typedef enum {
	USB_PHY_CTRL_OTG,
} usb_phy_controller_t;


typedef enum {
	USB_OTG_MODE_HOST,
	USB_OTG_MODE_DEVICE,
} usb_otg_mode_t;


typedef enum {
	USB_PHY_SPEED_UNDEFINED,
	USB_PHY_SPEED_LOW,
	USB_PHY_SPEED_FULL,
	USB_PHY_SPEED_HIGH,
} usb_phy_speed_t;


typedef struct {
	usb_phy_controller_t controller;
	usb_phy_target_t target;
	usb_otg_mode_t otg_mode;
	usb_phy_speed_t otg_speed;
	const void* ext_io_conf;
	const void* otg_io_conf;
} usb_phy_config_t;


typedef struct phy_context_t* usb_phy_handle_t;


// The last config the call got, and the handles the calls returned and released.
inline usb_phy_config_t usbPhyLastConfig = {};
inline usb_phy_handle_t usbPhyLastCreated = nullptr;
inline usb_phy_handle_t usbPhyLastDeleted = nullptr;

// A stand-in object whose address is the handle.
inline int usbPhyObject = 0;


inline esp_err_t usb_new_phy(const usb_phy_config_t* config, usb_phy_handle_t* handleRet) {
	EspStubLog("usb_new_phy");
	usbPhyLastConfig = *config;
	if (EspStubFails("usb_new_phy")) {
		*handleRet = nullptr;
		return ESP_FAIL;
	}

	*handleRet = reinterpret_cast<usb_phy_handle_t>(&usbPhyObject);
	usbPhyLastCreated = *handleRet;
	return ESP_OK;
}


inline esp_err_t usb_del_phy(usb_phy_handle_t handle) {
	EspStubLog("usb_del_phy");
	if (EspStubFails("usb_del_phy")) {
		return ESP_FAIL;
	}

	usbPhyLastDeleted = handle;
	return ESP_OK;
}
