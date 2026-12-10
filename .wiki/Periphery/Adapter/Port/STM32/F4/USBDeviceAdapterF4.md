# USBDeviceAdapterF4

The [USB device adapter](../../../USBDeviceAdapter.md) on the STM32F411 USB OTG FS controller, a Synopsys DesignWare core in device mode (DWC2, RM0383 section 22). The register code is shared with the other DWC2 families and lives in `Port/STM32/Common/USBDwc2.h`. The F4 file gives the family constants and the register accesses, and `Port/STM32/Common/PortBlockSearch.h` gives the first-fit FIFO allocation.

Header: `#include <Adapter/Port/STM32/F4/USBDeviceAdapterF4.h>`

Class: `USBDeviceAdapterF4`. Alias: `AUSB`. The constructor takes the peripheral handle, which defaults to `USB_OTG_FS`.

Enabled by `#define VHAL_STM32_F4_USB`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port. The check also needs the device's `USB_OTG_FS` definition, so a part without OTG FS gets no USB port. Including the header directly after the CMSIS device header also works.

The adapter does not set up the clock, the pins or the interrupt. The BSP does, before the first `SetParameters()`.

## Clock, Pins, Interrupt and Tick (BSP)

The USB clock is PLLQ. The demo's clock tree is HSE 25 MHz, PLL M 25, N 192, P 2 (96 MHz SYSCLK) and Q 4 (48 MHz for USB), in `.demo/STM32F4/BSP/BSP.cpp`. The OTG FS core needs 48 MHz from PLLQ, so the BSP must give that clock exactly.

```cpp
// The clock tree and the USB clock, as the demo's BSP sets them.
FLASH->ACR = FLASH_ACR_LATENCY_3WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
LL_RCC_HSE_Enable();
LL_RCC_PLL_ConfigDomain_SYS(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_25, 192, LL_RCC_PLLP_DIV_2);
LL_RCC_PLL_ConfigDomain_48M(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_25, 192, LL_RCC_PLLQ_DIV_4);
LL_RCC_PLL_Enable();
LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_OTGFS);
```

The clock enable (`RCC_AHB2ENR.OTGFSEN`) is checked by `Initialization()`. Without it, `SetParameters()` returns `notReady`.

Pins: PA11 (USB D-) and PA12 (USB D+) are alternate function 10 (`OTG_FS`) at very high speed with no pull, as the demo sets them with `LL_GPIO_SetAFPin_8_15(..., LL_GPIO_AF_10)`. Take the alternate function number from the device datasheet for another board.

Interrupt: `OTG_FS_IRQn` calls the adapter's `IrqHandler()`. The demo gives it priority 1 and SysTick priority 3, so the USB event handling is not delayed by the tick.

```cpp
extern "C" void OTG_FS_IRQHandler(void) {
	BSP::usbAdapter.IrqHandler();
}
```

Tick: the BSP's SysTick runs at 1 kHz and calls the adapter's `TickHandler()` every millisecond. This is a BSP requirement: the driven resume of `RemoteWakeup()` is ended by that call after 10 ms, so the tick must run whenever resume signalling is possible.

```cpp
extern "C" void SysTick_Handler(void) {
	System::TickHandler();
	BSP::usbAdapter.TickHandler();
}
```

## Initialization

`SetParameters()` returns `notSupported` for `highSpeed`, before it stores or applies anything. The OTG FS core has no high-speed PHY, so the port is full speed only. Otherwise `SetParameters()` runs the core reset (`GRSTCTL.CSRST`, then `AHBIDL`), forces the device mode (`GUSBCFG.FDMOD`) and waits 25 ms for it to take effect, sets the receive FIFO and the endpoint 0 IN block, and holds the device disconnected (`DCTL.SDIS`). `Connect()` clears the soft disconnect.

Every wait is bounded by time, not by a count of reads. The bounds are measured on the 1 ms tick, so the tick must be running during `SetParameters()`.

## Deinitialization

`Deinitialization()` soft-disconnects first (`DCTL.SDIS`), so the host sees the device detach, and abandons the transfers in flight. It then pulses the OTG FS reset bit of `RCC_AHB2RSTR`, which resets this instance only. The core's cached state (the address, the endpoints and the setup stage) returns to that of a fresh adapter, and the parameters stay. Until the next `SetParameters()` the operations that return a status return `noInit`. The clock, the pins and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`. The destructor turns an initialized port off.

## FIFO Layout

The F411 has 1.25 KB of dedicated FIFO RAM, 320 words (RM0383 section 22.1).

| Region | Words | Set by |
|--------|-------|--------|
| Receive FIFO | 0 to 63 | `GRXFSIZ` at initialization (64 words) |
| Endpoint 0 IN | 64 to 79 | `DIEPTXF0` at initialization: one 64-byte control packet |
| Other IN endpoints | first fit above 79 | `OpenEndpoint()` |

An IN endpoint's block is released when it closes, once the core has disabled it. An armed endpoint is disabled first, and its FIFO is flushed at the disable's end. `OpenEndpoint()` returns `outOfMemory` when no gap fits.

## Endpoints and Limits

The core has four endpoint numbers (`EndpointCount` 4), so `SetParameters()` accepts an `endpointCount` from 1 to 4. The endpoint buffers are in the FIFO RAM, so no packet memory is set up per endpoint. Isochronous endpoints are not implemented: `OpenEndpoint()` returns `notSupported` for them, and the contract lists that return.

## Family Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `EndpointCount` | 4 | IN and OUT endpoints, endpoint 0 included |
| `FifoWords` | 320 | Words of dedicated FIFO RAM |
| `RxFifoWords` | 64 | Words of the receive FIFO |
| `IsClockEnabled()` | | `RCC_AHB2ENR.OTGFSEN` is set |

The constants are in `USBDwc2F4Limits.h`, which the host tests and the arm size probe check.

## Size

The size probe `F4.size.SizeOtgFsF4` builds the adapter for the F411 at -Os (`-DSTM32F411xE`, the CMSIS Core and Device includes). Run it for the current numbers.
