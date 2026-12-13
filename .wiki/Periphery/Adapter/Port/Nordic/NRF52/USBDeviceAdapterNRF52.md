# USBDeviceAdapterNRF52

The [USB device adapter](../../../USBDeviceAdapter.md) on the nRF52840 `USBD` peripheral, full speed. The device core (`USBDevice`) decides what the bus traffic means. This adapter moves the packets, reports the events and keeps the controller state.

Header: `#include <Adapter/Port/Nordic/NRF52/USBDeviceAdapterNRF52.h>`

Class: `USBDeviceAdapterNRF52`. Alias: `AUSB`. The class has no constructor argument: the peripheral is the one at `NRF_USBD`.

The port includes `<nrf52/nrf52_erratas.h>`, which the MDK does not include itself. The MDK root (`bsp/stable/mdk`) is on the include path, so the include resolves.

## Supported and Not Supported

| Feature | State |
|---------|-------|
| Control endpoint 0 (SETUP, data and status stages, STALL) | Supported |
| Bulk endpoints, numbers 1 to 7, IN and OUT | Supported. The packet size is 8, 16, 32 or 64 |
| Interrupt endpoints, numbers 1 to 7, IN and OUT | Supported. The packet size is 1 to 64 |
| Isochronous endpoints | Not supported: `OpenEndpoint()` returns `notSupported` |
| Double-buffered endpoints | Not supported: `OpenEndpoint()` returns `notSupported` for a bulk endpoint, `invalidParameter` for another type |
| High speed | Not supported: `SetParameters()` returns `notSupported` for `highSpeed` |
| Remote wakeup | Supported, from a suspended bus. Resume is driven until the next start-of-frame |
| Start-of-frame events | Supported with `startOfFrameEvents` |

The nRF52840 USBD has isochronous endpoints in the hardware. The port does not use them, so an application that needs one must use another port.

## Clock and Interrupts

The port needs the 64 MHz crystal (HFXO), which `System::Init()` starts before the application's first `SetParameters()`. `Initialization()` returns `notReady` while the HFXO is not running.

The BSP enables the NVIC lines. The port does not change the priority or the enable of a line:

- `USBD_IRQn`: the application's `USBD_IRQHandler` calls `IrqHandler()`.
- `POWER_CLOCK_IRQn`: the application's `POWER_CLOCK_IRQHandler` calls `PowerIrqHandler()`. The port uses the POWER events only (USBDETECTED, USBPWRRDY and USBREMOVED). The clock events of the vector belong to the BSP.

`IrqHandler()` serves each event of the block. The SETUP event is served last, so the completions the hardware finished before the SETUP come first, as the contract asks.

## Power Detection

The port does not enable USBD until the supply is there, and does not set the pull-up until the supply and the peripheral are both ready:

1. `Initialization()` reads `POWER.USBREGSTATUS`. If VBUSDETECT is already set, the port enables USBD at once. Otherwise it waits for the USBDETECTED event.
2. USBDETECTED: the port enables USBD. The enable writes ENABLE and polls the READY event in EVENTCAUSE.
3. USBPWRRDY (OUTPUTRDY): the 3.3 V supply is ready.
4. `Connect()` records the request. The pull-up is set (`USBPULLUP.CONNECT`) only when the request, USBPWRRDY and the READY event are all present. A request made earlier waits for the events.
5. USBREMOVED: the port takes the pull-up off, abandons the transfers and disables USBD. The request of `Connect()` stays, so the next supply sets the pull-up again.

`Disconnect()` takes the pull-up off and forgets the request. The endpoints stay open, as the contract asks.

## State at Start (Bootloader Hand-over)

The UF2 bootloader below the application uses USBD before it jumps to the application. `Initialization()` therefore starts from a known state, whatever the bootloader left:

1. Turn the pull-up off (`USBPULLUP` = disabled).
2. Turn USBD off (`ENABLE` = disabled).
3. Clear the USBD and POWER USB events, and clear the pending bit of `USBD_IRQn` and `POWER_CLOCK_IRQn` in the NVIC.
4. Clear the transfer table and the state of the adapter, then set the interrupt enables.

The port does not touch the clock, the NVIC enable, or the pins. The BSP owns them.

## Endpoints and EasyDMA

The hardware has one EasyDMA channel per direction and endpoint, but the port allows one transfer at a time, for any endpoint. The rules are:

- An IN span must lie in RAM, the EasyDMA range of the nRF52840 (`0x20000000` to `0x3FFFFFFF`, the RAM of the chip is `0x20000000` to `0x2003FFFF`). `StartInTransfer()` returns `invalidParameter` for a span outside RAM.
- An OUT packet is received into a 64-byte RAM bounce buffer of its endpoint, then the CPU copies it to the caller's buffer. The caller's buffer can be anywhere.
- Each packet is one DMA, at most 64 bytes. The next IN packet starts only after the host acknowledged the previous one (EPDATA, or EP0DATADONE on endpoint 0).
- An OUT packet that does not fit the room left is dropped whole with `Error::DataOverrun`. The transfer completes with the bytes stored before it.
- An OUT endpoint NAKs while no transfer is armed, because its DMA is not started. No data is dropped.

The data toggle is reset to DATA0 on open and on `ClearStall()`.

## Control Stages (Endpoint 0)

| Stage | Port action |
|-------|-------------|
| SETUP | The eight bytes of `BMREQUESTTYPE`..`WLENGTHH` are passed to `onSetup`. A transfer in flight on endpoint 0 is abandoned without an event, the halt is cleared, and a pending SET_ADDRESS is discarded |
| IN, data | One DMA per packet from RAM. Each packet's acknowledgement (EP0DATADONE) starts the next |
| IN, status (empty span) | `TASKS_EP0STATUS` sends the zero-length packet. EP0DATADONE completes it |
| OUT, data or status | `TASKS_EP0RCVOUT` accepts the stage. Each packet is one DMA into the bounce buffer (ENDEPOUT0) |
| STALL | `TASKS_EP0STALL` halts endpoint 0. The hardware keeps the halt until the next SETUP, which the port clears |

SET_ADDRESS: the core calls `SetAddress()`, the address is recorded as pending, and the core starts the status stage on 0x80. The hardware writes USBADDR for SET_ADDRESS itself, since the register is read-only to software. The port applies the pending address to its own state at the status stage's completion, before that completion is reported. A SETUP before the status discards it.

## Errata

The MDK's `nrf52_erratas.h` lists the errata by number and gives no text. The names below are from the nrfx driver's `nrfx_usbd_errata.h`, which is the list of USBD anomalies that Nordic's driver applies. The port tests each one with the `nrf52_errata_N()` function of the MDK header, which returns true on the affected silicon.

| Number | nrfx name | On nRF52840 | What the port does |
|--------|-----------|-------------|--------------------|
| 166 | ISO double buffering not functional | Enabled | At the enable, writes the two registers at `USBD + 0x800` and `USBD + 0x804`, as nrfx does. The port has no isochronous endpoint, so the registers only keep the peripheral in the state the driver leaves it |
| 171 | USBD might not reach its active state | Enabled | Around the ENABLE write, writes `0xC0` to `0x4006EC14` (under the unlock sequence of `0x4006EC00`), then `0` after READY. Also written for a remote wakeup |
| 187 | USB cannot be enabled | Enabled | Before the ENABLE write, writes `3` to `0x4006ED14`, then clears it after READY (unless 211 is also enabled) |
| 199 | USBD cannot receive tasks during DMA | Enabled | Writes `0x82` to `0x40027C1C` when a DMA starts, and `0` when it ends |
| 211 | Device remains in SUSPEND too long | Enabled | Holds the `0x4006ED14` register at `3` from the enable until the disable |
| 223 | Unexpected behavior after reset | Not enabled (nRF52820 and nRF52833 only) | The check runs. It returns false on the nRF52840, so the first-enable repeat is not done |

Errata 223 is in the nrfx table, but its enable is gated to the nRF52820 and the nRF52833 in the MDK. The port keeps the check, so a later part that lists 223 is handled.

No anomaly of the USBD block is named in the MDK's `nrf52_erratas.h`. The list above comes from nrfx, which is the reference for the sequences only: the port's code is its own.

## Limits

| Item | Value |
|------|-------|
| Endpoint numbers | 1 to 7 in each direction. `endpointCount` up to 8, endpoint 0 included |
| Default `endpointCount` | 4 |
| Bulk packet size | 8, 16, 32, 64 |
| Interrupt packet size | 1 to 64 |
| Control packet size | 64 (`ControlMaxPacketSize`) |
| Speed | Full |
| Packet memory | None: the transfers read from RAM and OUT packets go through a 64-byte bounce buffer per endpoint, 512 bytes in all |

## Open Items for Hardware Verification

The sequences above follow the nrfx driver and the register names of the MDK. The following are not verified on the board yet:

- The EP0 data-stage choreography, in particular whether EP0DATADONE is raised per packet on a multi-packet IN data stage, and whether a status OUT needs EP0RCVOUT before its DMA.
- The remote wakeup end: the port ends the resume at the next start-of-frame.
- The SET_ADDRESS status: the hardware writes USBADDR; the port relies on that.
