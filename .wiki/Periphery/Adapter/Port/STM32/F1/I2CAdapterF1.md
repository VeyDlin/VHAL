# I2CAdapterF1

The [I2C adapter](../../../I2CAdapter.md) on the STM32F1 I2C1 and I2C2 peripherals (I2C v1, RM0008 chapter 26), master mode.

Header: `#include <Adapter/Port/STM32/F1/I2CAdapterF1.h>`

Class: `I2CAdapterF1`. Alias: `AI2C`. The class is standalone: it has its own copy of the transfers, the interrupt state machine and the timeouts, separate from the F4 copy, so each family is edited on its own.

## What the BSP must do

- Enable the bus clock (APB1) and set SCL and SDA to alternate function open drain before the first `SetParameters()`.
- Enable `I2C1_EV`, `I2C1_ER` (and the `I2C2` pair) in the NVIC, and call `IrqHandler()` from both vectors.
- Keep the remap and the pin conflicts of ES096 2.3.6 to 2.3.8 in mind (see below). The adapter does not check them.

## What works

Blocking and asynchronous reads and writes, with a register address of 1 or 2 bytes, `CheckDevice()`, `Scan()`, and the error callbacks, as the shared adapter. Standard mode and fast mode (400 kHz).

## ES096 workarounds in this adapter

The errata numbers are the ones of the summary table in ES096 Rev 15 (STM32F101x8/B, F102x8/B, F103x8/B medium-density, "Errata sheet"); the body text of the sheet repeats the headings one number off.

| Erratum | Effect | What the adapter does |
|---------|--------|-----------------------|
| 2.8.5 Setup time of a repeated START | Violated in standard mode between 88 and 100 kHz | Standard mode runs at 88 kHz (`ClockSpeedHz()`). Fast mode keeps 400 kHz, which the erratum does not affect. |
| 2.8.7 Analog filter holds a line low, BUSY stuck | Master mode cannot start after reset | `RecoverBus(scl, sda)` drives SCL and SDA by hand in the order of the erratum (steps 1 to 15), then pulses the software reset. Returns `error` if a line does not follow, and leaves the peripheral disabled. |
| 2.8.4 Misplaced STOP | After a void message the peripheral cannot send a START | `ResetPeripheral()` pulses SWRST. The application calls it after its own timeout on the START, as the erratum asks. It refuses while a transfer runs. The adapter does not time out on its own. |

The same items have the following numbers in the high-density sheet (ES0340 Rev 17, table of contents) and the connectivity sheet (ES022 Rev 11, saved as `es0119.txt`): 2.8.1 and 2.8.2 are ES0340 2.9.1 and 2.9.2 and ES022 2.8.1 and 2.8.2; 2.8.3 is ES0340 2.9.3 and ES022 2.8.3; 2.8.4 is ES0340 2.9.4 and ES022 2.8.4; 2.8.5 is ES0340 2.9.5 and ES022 2.8.5; 2.8.6 is ES0340 2.9.6 and ES022 2.8.6; 2.8.7 (analog filter) is ES0340 2.9.7 and ES022 2.8.7. The three sheets describe the same items, and the adapter applies the workarounds above to every part.

## BSP and application duties (not enforced by the adapter)

- 2.8.1 (events handled late) and 2.8.2 (data N-1 read after STOP in master receive): the erratum asks for DMA, or for the I2C interrupts at the highest priority so that the events are served before the next byte. Give the I2C vectors the highest priority.
- 2.8.3 SMBus: the peripheral does not NACK an invalid byte. Use a higher layer (the SMBAL pin or the ARA) to check writes.
- 2.8.6 (tVD;DAT in slave transmit with NOSTRETCH): slave mode is not supported by this adapter.
- 2.3.6: I2C2 shares its SMBA pin with SPI2_NSS and USART3_CK. Do not clock I2C2 with SPI2 or USART3 unless the erratum's conditions hold (SPI2 master with software NSS, or USART3 not synchronous).
- 2.3.7: I2C1 with SPI1 remapped in master mode conflicts on PB5. Do not use the remapped SPI1 in master mode with I2C1, and keep I2C1 clock off while SPI1 is remapped.
- 2.3.8: I2C1 with TIM3_CH2 remapped conflicts on PB5. TIM3_CH2 is input only in that case.

## Deinitialization

`Deinitialization()` ends a running transfer first: when the bus is busy it generates a stop condition, and the interrupts of the transfer are disabled. It then clears the software state and resets its own I2C instance through `LL_I2C_DeInit()`, which pulses only this instance's RCC reset bit, and the parameters are kept. The SCL and SDA pins are not changed by the call. Until the next `SetParameters()` the operations that need the port return `noInit`: `StartSlaveListen()`, `StopSlaveListen()`, `CheckDevice()`, `CheckDeviceAsync()`, `Scan()`, `ScanAsync()`, `ResetPeripheral()`, `RecoverBus()` and the byte-array reads and writes, synchronous and asynchronous. The clock, the pins and the NVIC lines stay with the BSP's `afterPeripheryDeinitialization`. The destructor turns an initialized port off.

## Not supported

- 10-bit addressing, slave mode, FastPlus (1 MHz; the F1 I2C v1 is limited to 400 kHz), asynchronous `CheckDevice()` and `ScanAsync()`, continuous reception (as the shared adapter).
