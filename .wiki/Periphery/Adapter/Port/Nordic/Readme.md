# Nordic port

The Nordic port runs VHAL on Nordic's Cortex-M4 parts. The first series is the nRF52 (the nRF52840 is the one tested), and the port folder is `Periphery/Adapter/Port/Nordic/NRF52/`. The layout follows the STM32 port: `Adapter.h` includes the series adapters, `Platform.h` includes the vendor headers, and `System.cpp` implements `System` for the chip.

## Selecting the port

| Macro | Meaning |
|-------|---------|
| `VHAL_NORDIC` | The Nordic port (`VHAL.h` includes `Adapter/Port/Nordic/Platform.h` and `Adapter.h`) |
| `VHAL_NORDIC_NRF52` | The nRF52 series. Required; `Platform.h` stops with an error without it |
| `VHAL_NORDIC_NRF52_SPI` | Includes `SpiAdapterNRF52.h`. The GPIO adapter is always included |

The build sets `VHAL_PORT` to `Nordic` and `VHAL_SERIES` to `NRF52` in `vhal.cmake`. It also needs the chip's MDK folder name, `VHAL_NRF_CHIP` (for example `nrf52840`).

## Vendor sources

`vhal.cmake` takes the two vendor checkouts as cache variables, so a worktree without its submodules can point at a populated copy:

| Variable | Default | Holds |
|----------|---------|-------|
| `VHAL_NRFX_DIR` | `Drivers/nrfx` | nrfx. Its `bsp/stable/mdk` holds `nrf.h`, the chip's device header, the startup file and `SystemInit` |
| `VHAL_CMSIS_CORE_DIR` | `Drivers/CMSIS/Core` | CMSIS 6. Its `CMSIS/Core/Include` holds the core headers |

The chip's startup (`gcc_startup_<chip>.S`) and `system_<chip>.c` are compiled with the application. The chip macro (`NRF52840_XXAA`) selects the device header and is set by the application.

## Start code

`System::Init()` runs `InitPlatform()` after the cycle counter is enabled. `InitPlatform()`:

1. moves `SCB->VTOR` to the application's vector table (`__isr_vector`), before any interrupt is enabled. The Nordic MBR and the SoftDevice sit below the application;
2. starts the 64 MHz crystal (HFXO): `TASKS_HFCLKSTART`, then a bounded wait for `EVENTS_HFCLKSTARTED`. A crystal that does not start stops the board with `System::Abort`;
3. configures SysTick for one interrupt per millisecond from `SystemCoreClock` (64 MHz). Its handler, `SysTick_Handler`, is the port's, and calls `System::TickHandler()`.

The application does not define `SysTick_Handler`.

The cycle counter (DWT) is the microsecond clock of `System::DelayUs`. `System::GetDeviceId()` returns the two words of the FICR device identifier.

## Pins

A pin is given by its number, `port * 32 + pin`: P0.02 is `2`, P1.15 is `47`. The nRF52840 has 32 pins on P0 and 16 on P1 (`P0_PIN_NUM` and `P1_PIN_NUM` in the MDK's `nrf52840_peripherals.h`), so the valid numbers are 0 to 47.

## What is in this port

| Part | Page | Notes |
|------|------|-------|
| GPIO | [GPIOAdapterNRF52](NRF52/GPIOAdapterNRF52) | Output, input, the pulls, drive strength and analog |
| SPI | [SPIAdapterNRF52](NRF52/SPIAdapterNRF52) | SPIM with EasyDMA, blocking transfers, modes 0 to 3 |

## Not in this port yet

- **Pin interrupts (GPIOTE).** Not in this milestone (issue #25). A GPIO in an interrupt or event mode returns `notSupported`, and its `onInterrupt` callback is never called.
- **Peripheral functions of a pin.** There is no alternate-function setup: each peripheral's adapter configures its own pins.
- **Asynchronous SPI.** The asynchronous calls return `notSupported`. Transfers wait until EVENTS_END, up to the timeout.
- **SPI slave mode.**
- **UICR.** The port never writes UICR. A build that defines `ENABLE_APPROTECT`, `CONFIG_GPIO_AS_PINRESET` or `CONFIG_NFCT_PINS_AS_GPIOS` changes the chip's UICR, and the demo does not define them.
