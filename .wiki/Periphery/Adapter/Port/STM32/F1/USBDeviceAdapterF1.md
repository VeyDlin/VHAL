# USBDeviceAdapterF1

The [USB device adapter](../../../USBDeviceAdapter.md) on the STM32F103 full-speed USB peripheral, `fsdev`. The F1 has its own copy of the register code: `Periphery/Adapter/Port/STM32/F1/USBFsdevF1.h`. It is not shared with the G4 file, so a fix in one family is not in the other. The F1 code follows the G4 port's behaviour where the hardware is the same, and it differs where the F1 is not the same (512 bytes of packet memory on a 32-bit stride, shared with bxCAN, no `BCDR`, and an external pull-up).

Header: `#include <Adapter/Port/STM32/F1/USBDeviceAdapterF1.h>`

Class: `USBDeviceAdapterF1`. Alias: `AUSB`. The constructor takes the peripheral handle, which defaults to `USB`.

Enabled by `#define VHAL_STM32_F1_USB`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port. The port uses the F1 CMSIS device definitions (`USB`, `RCC`, `USB_PMAADDR`), which must be included before this header, as `Adapter.h` does.

The adapter does not set up the clock, the pins or the interrupt. The BSP does, before the first `SetParameters()`.

The F103 has no OTG FS. The F105 and F107 connectivity lines have an OTG FS block, which is not this port. It is not done (see [Not Done](#not-done)).

## Clock and Interrupt (BSP)

The USB peripheral needs a 48 MHz clock. On the F103 it comes from the PLL through the USB prescaler, not from an HSI48 as on the G4. RM0008 section 7.3.2 (RCC_CFGR) gives the prescaler bit:

- `USBPRE` (bit 22) clear: the PLL clock is divided by 1.5. A 72 MHz PLL gives 48 MHz.
- `USBPRE` set: the PLL clock is not divided. Use it only with a 48 MHz PLL.

`USBPRE` must be valid before the USB clock is enabled in `RCC_APB1ENR`, and it cannot change while the clock is on.

The BSP order is:

1. Set the PLL to 72 MHz with `USBPRE` clear (or to 48 MHz with it set), and wait for the PLL to lock.
2. Keep APB1 at 13 MHz or more. ES096 2.12.4 (ES0340 2.15.4) says below 13 MHz an OUT packet of exactly the maximum size can be counted one byte short in `COUNTn_RX`. The erratum's other option, 10 MHz with receive blocks larger than the maximum packet, is not implemented. The BSP is responsible for the clock: the port does not check it.
3. Enable the USB clock in `RCC_APB1ENR` (`USBEN`).
4. Set the interrupt. Only `USB_LP_CAN1_RX0` (vector 20) serves the controller. `USB_HP_CAN1_TX` (vector 19) must stay disabled in the NVIC, otherwise the same flags are served from two vectors.
5. Make the pins PA11 (USB D-) and PA12 (USB D+) the USB pins, and wire the external 1.5 kohm pull-up on D+ (see [Connect and Disconnect](#connect-and-disconnect)).

```cpp
void BSP::InitUsbClock() {
	// USBPRE is clear: the 72 MHz PLL is divided by 1.5 to 48 MHz. The PLL must already be running.
	RCC->CFGR &= ~RCC_CFGR_USBPRE;
	RCC->APB1ENR |= RCC_APB1ENR_USBEN;

	// Only USB_LP serves the controller. USB_HP stays disabled in the NVIC.
	NVIC_SetPriority(USB_LP_CAN1_RX0_IRQn, 1);
	NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);
}
```

Notes:

- The vector function forwards to the adapter: `USB_LP_CAN1_RX0_IRQHandler` calls `BSP::usbAdapter.IrqHandler()`. The same vector serves bxCAN's RX0, so the CAN handler must dispatch to the CAN adapter when its flags are set, and to the USB adapter when the USB flags are set. The adapter does not check the CAN flags.
- `Initialization()` checks `RCC->APB1ENR` for the USB clock. Without it, `SetParameters()` returns `notReady`.
- The wakeup from suspend (`USBWakeUp`, vector 42) is not used for the low-power wait. ES096 2.2.8 (ES0340 2.3.8) states the PVD and USB wakeup signals are not usable as wakeup events in the low-power modes, so a sleeping application waits in `WFI` and wakes on the interrupts the USB raises. Do not wait on the wakeup event.

## Family Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `PmaBase` | `USB_PMAADDR` | Packet memory |
| `PmaSize` | 512 | Bytes of packet memory, shared with bxCAN |
| `PmaElementStride` | 4 | Bytes between 16-bit packet memory elements. Each halfword sits in the low 16 bits of a 32-bit word |
| `HardwareEndpointCount` | 8 | Endpoint registers |
| `IsClockEnabled()` | | The USB bus clock (`RCC->APB1ENR`, `USBEN`) is on |
| `IsSharedSramInUse()` | | The bxCAN clock (`RCC->APB1ENR`, `CAN1EN`) is on. The packet memory is the same SRAM as the CAN mailboxes |

The 512 bytes are read and written as 16-bit halfwords, but the CPU sees each halfword 4 bytes after the one before it. RM0008 section 23.3.1 gives the packet memory as 256 words of 16 bits, and the vendor's LL header gives the stride: `PMA_ACCESS` is 2 in `stm32f1xx_ll_usb.h`, so a packet-memory offset is doubled to get the CPU address. The port writes the packet bytes through that stride, and the host register model of the tests does the same.

## Initialization

`SetHighestEndpointNumber()` sets the size of the buffer table, as on the G4 port. The table is 8 bytes for each endpoint number it covers. It returns `busy` while connected or while an endpoint other than 0 is open, and `invalidParameter` for a number above 7.

`SetParameters()` returns `notSupported` for `highSpeed`, before it stores or applies anything. The F1 fsdev has no high-speed PHY, so the port is full speed only. Otherwise it stores the parameters and calls `Initialization()`:

1. Check the USB clock. `notReady` if off.
2. Check the bxCAN clock. `busy` if on, because the packet memory is shared with the CAN mailboxes and both cannot run in the same 512 bytes. The port refuses and changes nothing.
3. Check `endpointCount`. `invalidParameter` if 0 or above 8.
4. Call the `beforePeripheryInitialization` hook, if set.
5. Reset the peripheral: `FRES` for about 10 µs, then clear the control and interrupt registers.
6. Set the buffer table, clear every endpoint register.
7. Give endpoint 0 a 64-byte transmit buffer and a 64-byte receive buffer in packet memory, above the table.
8. Enable the interrupts: correct transfer, reset, suspend, wakeup, error and packet memory overrun. Start-of-frame too when `startOfFrameEvents` is set.
9. Set the function (`EF`). The pull-up is not in the device (see below).
10. Call the `afterPeripheryInitialization` hook, if set.

The NVIC is not touched. The BSP enables the line.

## Connect and Disconnect

The F103 has no internal pull-up register (`BCDR` is G4 and F4 only). D+ needs an external 1.5 kohm pull-up to 3.3 V, as DS5319 states in its USB note (the pin is pulled up by the board). The port cannot attach or detach the device on its own, so the pull-up is fixed.

- `Connect()` marks the bus connected and returns `notSupported`. The device is visible to the host as soon as the board is powered with the pull-up, so the call does nothing on the hardware. The core's `Start()` takes `notSupported` as success.
- `Disconnect()` abandons the transfers in flight, marks the bus detached and returns `notSupported`. The endpoints stay open, so the core can keep its configuration across a detach. A detached adapter refuses transfers with `notReady` and takes parameters again with `SetParameters()`, then `Connect()` attaches it once more.
- Both return `notReady` before `SetParameters()` succeeded.

`notSupported` is the honest answer for a fixed pull-up. The shared connection rules accept `notSupported` only where `IsConnected()` shows the state the call left (see `ExpectConnected` and `ExpectDisconnected` in `Common/Protocols/USB/.test/AdapterHelpers.h`).

## Deinitialization

`Deinitialization()` takes the device off the bus and resets the peripheral. The order is:

1. The clock check: without the USB clock (`USBEN` in `RCC_APB1ENR`) the call returns `notReady` and changes nothing.
2. `beforePeripheryDeinitialization`, the BSP hook. The port cannot switch the D+ pull-up off, so the hook is where the board removes the pull-up (for example a GPIO that drives D+ low through a transistor, or a pull-up on a switchable pin). If the BSP sets no hook, the pull-up stays on and the host still sees the device after the call. A failing hook stops the call, and the device stays as it was.
3. `Disconnect()`: transfers in flight are abandoned, and `IsConnected()` turns false.
4. The USB reset bit (`USBRST` in `RCC_APB1RSTR`) is pulsed, which clears the peripheral's registers. The clock bit is not touched.
5. The software state is cleared, and `afterPeripheryDeinitialization` runs.

The operations that return a status return `noInit` after the call: `Connect()`, `Disconnect()`, `SetHighestEndpointNumber()`, `SetAddress()`, `OpenEndpoint()`, `CloseEndpoint()`, `StartInTransfer()`, `StartOutTransfer()`, `Stall()`, `ClearStall()` and `RemoteWakeup()`. `SetParameters()` brings the device back, and then `Connect()` attaches it. The destructor calls `Deinitialization()` only for an initialized adapter. The BSP must mask the USB interrupt (NVIC) around the call, as for `Disconnect()`, because `IrqHandler()` may run meanwhile.

## Endpoints and Packet Memory

- Endpoint 0 uses 128 bytes of packet memory: 64 transmit and 64 receive. Opened at initialization.
- Other endpoints are placed in the first free block that fits (first-fit). `OpenEndpoint()` returns `outOfMemory` when none fits.
- A double-buffered bulk endpoint uses two blocks of its packet size, one per hardware buffer.
- `OpenEndpoint()` checks `endpointCount`, the type and the packet size:
  - Control type is refused.
  - Bulk: 8, 16, 32 or 64 bytes.
  - Interrupt: 1 to 64 bytes.
  - Isochronous: the adapter accepts 1 to 1023 bytes. The packet memory decides whether it fits (see [Limits](#limits)).
- The two directions of one endpoint number share one endpoint register (EP`n`R). The rules are the G4 ones: both directions must have the same type, a double-buffered request beside an open other direction returns `notSupported`, and IN `0x81` with OUT `0x02` can both be double-buffered.
- `CloseEndpoint()` and `CloseAllEndpoints()` free the blocks. A completion the interrupt still holds for a closed direction only clears its `CTR` flag, and `OpenEndpoint()` clears the flag of the direction it opens and no other.

### Packet memory cost

Each bulk endpoint takes one block of its packet size per direction, and a double-buffered one takes two. An OUT block is the packet size rounded to an even number of bytes, and to a multiple of 32 bytes above 62 bytes, because `COUNT_RX` can express only those sizes (RM0008 section 23.5.3). An IN block is its byte length rounded to an even number. Blocks start on a 4-byte boundary, so a block that is not a multiple of four leaves a gap.

Packet memory holds the buffer table (8 bytes per number up to the highest one set) and endpoint 0 (128 bytes). With numbers 0 to 2 the table is 24 bytes, so 360 bytes remain for the other endpoints, and with the full table 320.

## SET_ADDRESS

`SetAddress()` stores the address as pending. The port writes it into `DADDR` at the end of the endpoint 0 IN transfer that is the status stage of SET_ADDRESS. A SETUP before the status discards the pending address.

## Suspend and Resume

The F1 errata for suspend change the port's flow, so they are handled in the port:

- ES096 2.12.1 (ES0340 2.15.1): a K-state seen outside a suspend leaves a `RESUME RECEIVED` pending, and `FSUSP` then raises a wakeup at once. The erratum's workaround is a software reset before `FSUSP`, which the port always does. `FRES` clears the endpoint registers and the function address, so the port waits for `RESET` in `ISTR` with a bounded poll, and then restores `DADDR` and the endpoint registers. The core does not see this reset as a bus reset: `onBusReset` is not reported.
- ES096 2.12.2 (ES0340 2.15.2): after a remote wakeup, the SUSP interrupt is masked for three ESOF ticks (`SuspendMaskTicks`). In RM0008 `SUSPM` (bit 11 of `CNTR`) set enables the SUSP interrupt, so the mask clears `SUSPM` and sets it again after the third tick. The erratum's wording is inverted against the reference manual, and the port follows the manual.
- ES096 2.12.3 (ES0340 2.15.3): the CRC16 written into the buffer is wrong. The errata table lists it as not affected on these devices, and it has no port workaround.

`RemoteWakeup()` returns `notReady` while a wakeup is already being signalled, as the G4 port does.

## Interrupts and Errors

`IrqHandler()` serves the whole controller. The application calls it only from `USB_LP_CAN1_RX0_IRQHandler`. It handles:

| Flag | Action |
|------|--------|
| Reset | Closes all endpoints except 0, opens endpoint 0 again, drops a pending address and reports `onBusReset` |
| Suspend | Clears the pending resume (ES096 2.12.1, see above), enters low-power mode and reports `onSuspend` |
| Wakeup | Leaves low-power mode and reports `onResume`. This is the host's resume and ends a remote wakeup's mask |
| Error | Clears the flag. Reports `Error::Unknown` |
| Packet memory overrun | Clears the flag. Reports `Error::Unknown` |
| Start of frame | Clears the flag. Reports `onStartOfFrame` when `startOfFrameEvents` is set |
| Expected start of frame | Ends the resume signalling of `RemoteWakeup()` after its last frame, ends the SUSP mask, and reports `onResume` |
| Correct transfer | Serves each endpoint in turn, until none is left |

- `DataOverrun` is reported when an OUT packet does not fit the room left in its buffer.
- `ISTR.ERR` is one bit for every bus error (RM0008 section 23.5.1), so the port cannot tell a CRC error from the others. It reports `Error::Unknown`, and the CRC rule of the shared tests is not run on this port.
- `USB_HP_CAN1_TX` must stay disabled. Otherwise the same flags are served from two vectors.

## Errata

| Erratum | Item | Port |
|---------|------|------|
| ES096 2.12.1 / ES0340 2.15.1 | False wakeup for a K-state before suspend | Handled: a reset (`FRES`) is forced before `FSUSP`, see [Suspend and Resume](#suspend-and-resume) |
| ES096 2.12.2 / ES0340 2.15.2 | SUSP mask of three ESOF ticks on remote wakeup | Handled: `SuspendMaskTicks` = 3. The erratum's wording is inverted against RM0008, see above |
| ES096 2.12.3 / ES0340 2.15.3 | Wrong CRC16 written into the buffer | Not affected in the errata table. No port workaround |
| ES096 2.12.4 / ES0340 2.15.4 | Below 13 MHz APB1, an OUT count can be one byte short | BSP constraint: APB1 at 13 MHz or more. The port does not check it |
| ES096 2.2.8 / ES0340 2.3.8 | PVD and USB wakeup are not usable as wakeup events | Not used. A sleeping application waits in `WFI` |

## Isochronous Endpoints

The F1 port carries isochronous endpoints with the same register model as the G4 port (see [USBDeviceAdapterG4](../G4/USBDeviceAdapterG4.md#isochronous-endpoints)): `EP_TYPE` is `ISO`, `STAT` stays `VALID`, `SW_BUF` is never written, and each completion zeroes the count of the buffer it no longer selects. The packet memory is the 512-byte pool, so an isochronous endpoint of 196 bytes takes 392 or 448 bytes, and two of them do not fit beside the table. The isochronous behaviour rules of the host tests run on this port. The budget rules of `AdapterMemoryRules.h` are written for the G4's 1024 bytes, so a fixture declares `SupportsIsochronousBudget = false` to skip them, and the F1 checks the 512-byte bounds itself in `TestIsochronousBudget`, derived from `USBFsdevF1Limits.h`. An IN endpoint takes two blocks of its even size: 160 bytes fill the 320 bytes left after the table of eight numbers and endpoint 0, and 162 is refused (the second block would end at 518). An OUT endpoint takes two blocks rounded to 32 bytes above 62: 160 fits and 161 is refused.

## Limits

| Item | Value |
|------|-------|
| Endpoint numbers | 1 to 7 can be opened (`endpointCount` up to 8, endpoint 0 included). A number above the highest one set by `SetHighestEndpointNumber()` is `invalidParameter` |
| Default `endpointCount` | 4 |
| Packet memory | 512 bytes, shared with bxCAN. The USB refuses to start while the CAN clock is on (`busy`), and the CAN refuses while the USB clock is on (see [CANAdapterF1](CANAdapterF1.md#shared-sram-with-usb-stm32f103xb-and-xe)) |
| Endpoint 0 packet memory | 128 bytes |
| Buffer table | 8 bytes per endpoint number up to the highest one in use: 64 bytes by default, 24 bytes for numbers 0 to 2 |
| Bulk packet size | 8, 16, 32, 64 |
| Interrupt packet size | 1 to 64 |
| Isochronous packet size | 1 to 1023 accepted. The 512-byte pool decides what fits, and a larger one is `outOfMemory` |
| Speed | Full |
| Pull-up | External, on D+. Not controlled by the port |

## Not Done

- F105 and F107 OTG FS: a different block (`dwc2`), not this fsdev port. Needs an F1 DWC2 variant or its own copy of the `USBDwc2.h` code. The owner rule for this track keeps the shared `Common/USBDwc2.h` unchanged.
- No hardware run on an F103 yet.

## Tests

The host tests are in `Periphery/Adapter/Port/STM32/F1/.test`:

- `TestAdapterRulesF1.cpp` and `TestStateRulesF1.cpp` run the shared rules of `Common/Protocols/USB/.test` against the F1 port, with the rules the F1 does not support switched off by a trait each.
- `TestUsbF1Port.cpp` covers the F1 behaviour the shared rules do not: the 32-bit stride, the 512-byte double-buffer and isochronous budgets, the clock and shared-memory refusals, the fixed pull-up, and the two ES096 workarounds. The CAN side of the shared-SRAM refusal is in `TestCanAdapterF1.cpp`.
- The connect helpers of `Common/Protocols/USB/.test/AdapterHelpers.h` expect `notSupported` only from a Sim that declares `fixedPullUp = true`. Only the F1 simulator declares it, so every other port still has to return `ok`.
- `size/SizeUsbF1.cpp` measures the adapter's code and data size (`F1.size.SizeUsbF1`). The row is text 7370, data 0, bss 64, total 7434 bytes (the Arm GCC build of the `config-usb` configuration).

The register model is `.test/shim/SimFsdevF1Controller.h`. It is the F1 model of the fsdev block, with the 512-byte packet memory, the 32-bit stride, the `FRES` reset and `SUSPM`.
