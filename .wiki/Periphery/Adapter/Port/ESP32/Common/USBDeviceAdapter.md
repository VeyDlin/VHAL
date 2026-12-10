# USBDeviceAdapter (ESP32-P4)

The USB device adapter on the ESP32-P4 OTG HS core (Synopsys DWC2 4.00a), through the UTMI PHY. It runs at high speed when `parameters.highSpeed` is set, and at full speed otherwise. The shared USB device stack ([Common/Protocols/USB](../../../../../Common/Protocols/USB/README.md)) runs on it unchanged.

Header: `#include <Adapter/Port/ESP32/Common/USBDeviceAdapterESP.h>`, included by the port when `VHAL_ESP32_USB_DEVICE` is defined. The ESP-IDF component `usb` is in the `REQUIRES` list of `main/CMakeLists.txt`, because the adapter calls `usb_new_phy()` and `usb_del_phy()`. The header stops the build on any ESP32 target other than the P4 (`CONFIG_IDF_TARGET_ESP32P4`).

Class: `USBDeviceAdapterESP<Family>`. The P4 family is `USBDwc2FamilyP4`. Alias: `AUSB` is `USBDeviceAdapterESP<USBDwc2FamilyP4>`. The register code is `Common/USBDwc2ESP.h`, a copy of the F4 core changed for the P4. The limits are in `Common/USBDwc2P4Limits.h`.

## Speed

`parameters.highSpeed` selects the speed the core asks for at the enumeration. Set, `DCFG.DSPD` is 0, which is high speed (ST HAL `stm32f4xx_ll_usb.h:269`, `USB_OTG_SPEED_HIGH`). Clear, `DCFG.DSPD` is 1, which is full speed on the HS PHY (`stm32f4xx_ll_usb.h:270`, `USB_OTG_SPEED_HIGH_IN_FULL`). Both run through the same PHY, which is opened at high speed, because IDF's UTMI path accepts only that speed (`components/usb/usb_phy.c:197`).

The speed of the connection is read from `DSTS.ENUMSPD` when the enumeration is done (ENUMDNE). 0 is high speed (`stm32f4xx_ll_usb.h:312`, `DSTS_ENUMSPD_HS_PHY_30MHZ_OR_60MHZ`), and 1 is full speed on a 30/60 MHz PHY (`stm32f4xx_ll_usb.h:313`). The bus reset event (`onBusReset`) is raised there, with that speed. USBRST still does the reset work: it clears the address, flushes the TX FIFOs, closes the endpoints other than 0, and opens endpoint 0 again with 64 bytes. Any other value of `ENUMSPD` is an error of the port (`Error::Unknown`), and no event is raised.

Until the first enumeration, and after each USBRST, the endpoint limits are the full-speed ones. The port's `SetParameters()` accepts `highSpeed` and stores it; the device stack's `MaxSpeed()` then reports High.

The turnaround time (`GUSBCFG.TRDT`) is not changed for high speed. The sources read give no high-speed value for it. IDF's host path sets only the timeout calibration and the UTMI interface at high speed (`usb_dwc_hal.c:117-119`), so the reset value of the chip is kept.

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
| Receive FIFO | 256 words, written to `GRXFSIZ` (0x024), at both speeds | The adapter's choice, not a chip value. The minimum is 130 words for one 512-byte packet (IDF `usb_dwc_hal.c:243`, "Two lines are reserved for status quadlets"). Two 512-byte packets with their status words need 258 words, so the second waits until the first is popped. The core NAKs a packet that does not fit (TRM 44.4.6.2, the device OUT transaction) |
| TX FIFO of a bulk IN endpoint | Two packets: 256 words at high speed (2 x 128), 32 at full speed (2 x 16) | `ApplyOpen()` and `OpenEndpoint()` in `USBDwc2ESP.h`. The TX blocks are placed first-fit above the receive FIFO and EP0. Two 512-byte bulk IN endpoints take words 272 to 784, and a third does not fit in the 896 |
| Packet size, endpoint 0 | 64 bytes at both speeds | USB 2.0 section 5.5.3 |
| Packet size, bulk | 8, 16, 32 or 64 at full speed; 512 at high speed only | USB 2.0 section 5.8.3 |
| Packet size, interrupt | Up to 64 at full speed; up to 1024 at high speed | USB 2.0 section 5.7.3 |
| Packet size, isochronous | Up to 1023 at full speed; up to 1024 at high speed. A size in range returns `notSupported`, because the port has no isochronous endpoints yet | USB 2.0 section 5.6.3 |

The FIFO layout is the same at both speeds, so the full-speed layout does not change when `highSpeed` is clear. A packet size out of its range is `invalidParameter`.

Only endpoints 0 to 7 are used. OUT endpoints 8 to 15 are not opened. The slave family (`USBDwc2FamilyP4`, `AUSB`) uses no DMA: the core runs with `GAHBCFG.DMAEN = 0`. The buffer DMA family is described below.

The GUSBCFG reset value on the chip is `0x00001408`. Its turnaround field `TRDT` is 5, which is the value for the 16-bit UTMI PHY the adapter uses. The adapter sets `PHYIF` (bit 3), clears `ULPI_UTMI_SEL` (bit 4) and `PHYSEL` (bit 6), and sets `TOUTCAL` to 5 (IDF `usb_dwc_hal.c:118`, the host path).

## B-Session Override

The adapter sets `GOTGCTL.BVALOEN` (bit 6) and `GOTGCTL.BVALOVAL` (bit 7) before the soft connect. The ST HAL sets the same two bits before it connects (`stm32f4xx_ll_usb.c:318-320`; bit positions in `stm32f412cx.h:11640-11643`).

The reason is the board: B-session valid reads 0 with the cable attached, so the core would not see a session and would not enumerate. The override makes the core treat the session as valid.

## Buffer DMA Family

`AUSBBufferDma` (`USBDeviceAdapterESP<USBDwc2FamilyP4BufferDma>`) is the same core in buffer DMA mode. The core's AHB master moves the packets between the FIFOs and memory, so the CPU does no FIFO access. The slave FIFO cost about 80 CPU cycles per word on the P4. `GAHBCFG.DMAEN` is set with the single AHB burst (`HBSTLEN` 0, as IDF sets it, `usb_dwc_hal.c:90`), and the receive FIFO interrupt is masked, as ST does (`stm32f4xx_ll_usb.c:441`). The class and the rest of the adapter are unchanged. The slave family stays the default.

The DMA family and its alias are in their own header, `#include <Adapter/Port/ESP32/Common/USBDeviceAdapterBufferDmaESP.h>`, which includes IDF's `esp_cache.h`. That header is in the IDF component `esp_mm`, so a build that uses `AUSBBufferDma` adds `esp_mm` to the `REQUIRES` list of its component. A slave-mode build does not include that header and does not need `esp_mm`.

What the mode does:

- Endpoint 0 always goes through its own bounce slots, one packet at a time. The SETUP packets are written to a setup area, which the port reads after the SETUP interrupt.
- Another endpoint goes zero-copy when its span qualifies (below). The core reads or writes the span directly. Otherwise each packet goes through the endpoint's 512-byte bounce slot.
- A closed, stalled or abandoned endpoint is pointed back at its bounce slot, so no caller span stays armed.

Alignment rules for zero-copy:

| Direction | The span qualifies when |
|-----------|-------------------------|
| IN | The start is 4-byte aligned, the span is reachable by the DMA, and its packets fit the transfer size (19 bits) and the packet count (10 bits). The span is written back from the cache, and the whole transfer is armed at once. |
| OUT | The start and the size are multiples of 64 bytes, the size is a whole number of packets, the span is reachable, and the packets fit the same limits. The span is written back before the arm, and invalidated after the completion. The received length is the armed size less the transfer size the core left. |

A span that does not qualify goes packet by packet through the bounce slot, and a packet that does not fit the caller's room is dropped with `DataOverrun`, as in slave mode.

The RAM cost is the bounce store: 192 + 7 x 2 x 512 = 7360 bytes on the P4 (the setup area and endpoint 0 slots of 64 bytes each, and one 512-byte IN and one 512-byte OUT slot for each of endpoints 1 to 7). The store is cache-line aligned, and it must be in internal RAM. `Initialization()` returns `notReady` when the store is not reachable by the DMA. The 512-byte slot is the limit: `OpenEndpoint()` of an endpoint other than 0 with a packet above 512 bytes returns `notSupported` (for example an interrupt endpoint of 1024 bytes at high speed).

Cache sync (IDF `components/usb/hcd_dwc.c:300-320`): the family writes back the memory the core reads (`esp_cache_msync` with `ESP_CACHE_MSYNC_FLAG_DIR_C2M` and `UNALIGNED`), and invalidates the memory the core wrote (`DIR_M2C`, always on cache-line aligned ranges, since M2C refuses `UNALIGNED`). `esp_cache_msync` takes no blocking lock in interrupt context: its mutex is taken only from a task that can yield (`components/esp_mm/esp_cache_msync.c:44-79`), and the port calls it from `IrqHandler()`.

Control transfers in this mode follow ST's DMA path. The SETUP arm is enabled with EPENA, as `USB_EP0_OutStart` does (`stm32f4xx_ll_usb.c:1378-1412`). The setup handler runs before the arm is prepared again (`stm32f4xx_hal_pcd.c:2354-2375`). A data stage on endpoint 0 OUT must therefore be started from the setup callback. A data stage started later finds the SETUP arm enabled, and the port cannot rewrite its transfer size. The status packet of a control read lands on that enabled arm and completes with no data.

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

The host tests are `Periphery/Adapter/Port/ESP32/.test/TestUsbDeviceAdapterP4.cpp` and `TestUsbDeinitializationP4.cpp`. They run the real adapter class on a register model of the core (`.test/shim/SimDwc2P4Controller.h`), with IDF stubs for the PHY and the interrupt. They check the order of the calls, the failure rules above, the limits and the B-session override. The high-speed cases check DCFG.DSPD, the speed of the enumeration event, the bulk 512 limit at each speed, the FIFO layout with two 512-byte bulk IN endpoints, the default layout, and a 512-byte bulk OUT packet stored whole. The model's `HostBusReset()` runs the enumeration after USBRST, at full speed unless it is given 0. Run them with `./test.cmd ESP32`.

The buffer DMA tests are `TestUsbDeviceAdapterP4Dma.cpp`. They cover enumeration, a control OUT data stage, back-to-back SETUP, zero-copy IN and OUT (full and short packets, with and without a zero-length packet), the bounce path, overrun, stall, closing and bus reset while armed, and the 1024-byte refusal, at both speeds.

The host tests do not run the device. The board confirms the register readings above, the enumerated speed, and the FIFO push and pop base, which is not settled from the sources.
