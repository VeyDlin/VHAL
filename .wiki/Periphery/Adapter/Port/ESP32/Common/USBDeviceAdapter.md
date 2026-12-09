# USBDeviceAdapter (ESP32-P4)

The USB device adapter on the ESP32-P4 OTG HS core (Synopsys DWC2 4.00a), running at full speed through the UTMI PHY. The shared USB device stack ([Common/Protocols/USB](../../../../../Common/Protocols/USB/README.md)) runs on it unchanged.

Header: `#include <Adapter/Port/ESP32/Common/USBDeviceAdapterESP.h>`, included by the port when `VHAL_ESP32_USB_DEVICE` is defined. The ESP-IDF component `usb` is in the `REQUIRES` list of `main/CMakeLists.txt`, because the adapter calls `usb_new_phy()` and `usb_del_phy()`. The header stops the build on any ESP32 target other than the P4 (`CONFIG_IDF_TARGET_ESP32P4`).

Class: `USBDeviceAdapterESP<Family>`. The P4 family is `USBDwc2FamilyP4`. Alias: `AUSB` is `USBDeviceAdapterESP<USBDwc2FamilyP4>`. The register code is `Common/USBDwc2ESP.h`, a copy of the F4 core changed for the P4. The limits are in `Common/USBDwc2P4Limits.h`.

## Speed

Full speed only. The USB device stack is full speed only, and the packet limits and the FIFO layout are sized for it. The PHY is opened at high speed, because IDF's UTMI path accepts only that speed (`components/usb/usb_phy.c:197`). The core runs at full speed through `DCFG.DSPD = 1`, which is full speed on the HS PHY (ST HAL `stm32f4xx_ll_usb.h:270`, `USB_OTG_SPEED_HIGH_IN_FULL`). High speed is #145 and is not built.

The enumerated speed is checked after the bus reset. `DSTS.ENUMSPD = 1` is accepted as full speed (ST HAL `stm32f4xx_ll_usb.h:313`). Any other value is an error of the port, as on the F4 core.

## What the Adapter Owns

The adapter owns two things beyond the core's registers:

| Resource | Acquired | Released |
|----------|----------|----------|
| PHY | `usb_new_phy()` with `USB_PHY_CTRL_OTG`, `USB_PHY_TARGET_UTMI`, `USB_OTG_MODE_DEVICE`, `USB_PHY_SPEED_HIGH`. IDF enables the bus clock and the PHY clock and resets the core and the PHY | `usb_del_phy()` |
| Interrupt | `esp_intr_alloc(ETS_USB_OTG_INTR_SOURCE, ESP_INTR_FLAG_INTRDISABLED, ...)` (source 93, TRM interrupt table 11.4-1). No IRAM flag: the handler calls the stack's callbacks, which are in flash | `esp_intr_free()` |

The handler is the adapter's own. `IrqHandler()` runs from the interrupt the adapter allocated, so the BSP has no vector function to write.

### Initialization

`Start()` of the device stack calls `SetParameters()`, which calls `Initialization()`. The order is:

1. Acquire the PHY (`usb_new_phy()`). A failure returns `notReady`.
2. Allocate the interrupt disabled (`esp_intr_alloc()`). A failure returns `notReady`.
3. Run the core's initialization: the B-session override, the PHY clock, the device setup, the FIFO layout, the interrupt mask.
4. Enable the interrupt (`esp_intr_enable()`) last. A failure returns `unknownError`.

A step that fails releases what this call acquired, in reverse order, and leaves nothing held. What an earlier successful call holds is kept.

### Deinitialization

1. The before-hook of the core runs.
2. If the adapter is connected, it disconnects (`DCTL.SDIS` is set, so the host sees the device detach).
3. `ReleasePeripheral()` frees the interrupt (`esp_intr_free()`), then deletes the PHY (`usb_del_phy()`).
4. If step 3 fails, the call returns that status and the adapter stays initialized. A second call finishes the work.
5. The core's cached state is cleared, the state becomes deinitialized, and the after-hook runs.

Until the next successful `SetParameters()`, every operation returns `noInit`. The destructor deinitializes an initialized adapter.

## Limits

| Limit | Value | Read from |
|-------|-------|-----------|
| IN and OUT endpoints, endpoint 0 included | 8 | `GHWCFG4.ineps = 7`, read on the chip. The field counts from 0 |
| Dedicated FIFO RAM | 896 words | `GHWCFG3.dfifodepth = 896`, read on the chip. `GDFIFOCFG.epinfobaseaddr = 896` agrees |
| Receive FIFO | 256 words, written to `GRXFSIZ` (0x024) | The adapter's choice, not a chip value. The minimum is 130 words for one 512-byte packet (IDF `usb_dwc_hal.c:243`) |
| Packet size | 64 bytes on an endpoint, bulk 8, 16, 32 or 64 | As the F4 adapter, for full speed |

Only endpoints 0 to 7 are used. OUT endpoints 8 to 15 are not opened. No DMA is used: the core runs in slave mode, `GAHBCFG.DMAEN = 0`.

The GUSBCFG reset value on the chip is `0x00001408`. Its turnaround field `TRDT` is 5, which is the value for the 16-bit UTMI PHY the adapter uses. The adapter sets `PHYIF` (bit 3), clears `ULPI_UTMI_SEL` (bit 4) and `PHYSEL` (bit 6), and sets `TOUTCAL` to 5 (IDF `usb_dwc_hal.c:118`, the host path).

## B-Session Override

The adapter sets `GOTGCTL.BVALOEN` (bit 6) and `GOTGCTL.BVALOVAL` (bit 7) before the soft connect. The ST HAL sets the same two bits before it connects (`stm32f4xx_ll_usb.c:318-320`; bit positions in `stm32f412cx.h:11640-11643`).

The reason is the board: B-session valid reads 0 with the cable attached, so the core would not see a session and would not enumerate. The override makes the core treat the session as valid.

## Usage Example

Declare one adapter in the BSP and give it to the device stack. The interrupt drives that one instance, so the device must use the same adapter. The adapter attaches its own interrupt, so the BSP needs no vector function.

```cpp
// One adapter for the device. It owns the PHY and the interrupt from its first SetParameters().
AUSB usb;

// The device stack, as the F4 demo builds it.
USBFunction* functions[] = { &vendor };
USBDevice device(usb, AppUsb::Set, functions);

int main() {
	BSP::Init();
	SetUniqueSerialNumber();

	ResultStatus status = device.Start(USBDeviceAdapter::Parameters());
	if (status != ResultStatus::ok) {
		System::CriticalError("USB start failed");
	}

	while (true) {
		device.Process();
	}
}
```

The descriptors, the functions and the serial number are the same as for any device on the stack. See the [USB device stack README](../../../../../Common/Protocols/USB/README.md).

## Tests

The host tests are `Periphery/Adapter/Port/ESP32/.test/TestUsbDeviceAdapterP4.cpp` and `TestUsbDeinitializationP4.cpp`. They run the real adapter class on a register model of the core (`.test/shim/SimDwc2P4Controller.h`), with IDF stubs for the PHY and the interrupt. They check the order of the calls, the failure rules above, the limits and the B-session override. Run them with `./test.cmd ESP32`.

The host tests do not run the device. The board confirms the register readings above, the enumerated speed, and the FIFO push and pop base, which is not settled from the sources.
