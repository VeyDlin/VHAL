#pragma once
#include <Protocols/BLE/AdvertisingDataBuilder.h>
#include <array>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// The HID values of the advertising data and of the GAP appearance. The service UUID is 0x1812 and the appearances are the codes of the
// ESP-IDF's HID device (ESP_HID_APPEARANCE_* in esp_hid_common.h): generic 0x03C0, keyboard 0x03C1 and mouse 0x03C2. The old nRF8001 driver
// advertises the same service (BLEHIDPeripheral.h, "1812"). A host finds an HID device by the service UUID in the advertising data, and
// the appearance tells it what kind of device it is.
class HidAdvertising {
public:
	static constexpr uint16 serviceUuid = 0x1812;
	static constexpr uint16 appearanceGenericHid = 0x03C0;
	static constexpr uint16 appearanceKeyboard = 0x03C1;
	static constexpr uint16 appearanceMouse = 0x03C2;


	// Adds the complete list of 16-bit service UUIDs with the HID service. The structure is refused with outOfRange when it does not fit.
	static ResultStatus AddServiceUuid(AdvertisingDataBuilder& builder) {
		const std::array<uint16, 1> uuids = { serviceUuid };
		return builder.AddUuids16(uuids);
	}
};
