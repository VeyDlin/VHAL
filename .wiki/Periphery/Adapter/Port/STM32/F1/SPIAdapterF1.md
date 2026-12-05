# SPIAdapterF1

The [SPI adapter](../../../SPIAdapter.md) on the STM32F1 SPI1, SPI2 and SPI3 peripherals (SPI v1), master or slave, 8-bit frames.

Header: `#include <Adapter/Port/STM32/F1/SPIAdapterF1.h>`

Class: `SPIAdapterF1`. Alias: `ASPI`. The class derives from `SPIAdapterSpi` (`Adapter/Port/STM32/Common/SPIAdapterSpi.h`), which the F4 adapter also derives from: the transfers, the waits, the interrupts and the clock choice are one implementation.

## What the BSP must do

- Enable the instance clock before `SetParameters()`. SPI1 is on APB2; SPI2 and SPI3 are on APB1.
- Configure the pins with the GPIO adapter: SPI1 PA4 (NSS), PA5 (SCK), PA6 (MISO), PA7 (MOSI) by default, and `SPI1_REMAP` moves them to PA15, PB3, PB4 and PB5 (RM0008, section 9.3, AFIO_MAPR). SPI3 has its own remap. The pins are set with `AlternateInit()` with `alternate` zero.
- Forward `SPIx_IRQn` to `IrqHandler()`.
- Pass the bus clock (the APB clock the instance is on) to the constructor, or the clock of the prescaler is unknown.

## What works

The methods are those of the shared SPI adapter: `SetParameters()`, the blocking and asynchronous writes, reads and full-duplex transfers, continuous receive, the aborts and the error callback. Each is as on the F4 (see SPIAdapterF4.md). The error flags are `OVR` and `MODF`, and `CRCERR` is cleared without a report.

## Not supported

- The TI frame format. The F1 SPI has no TI protocol setting and no frame-format error flag (RM0008, SPI chapter), so the F1 adapter neither sets a protocol nor reports `FrameFormat`.
- Continuous transmit: `SetContinuousAsyncTxMode(true)` returns `notSupported`.
- CRC. The CRC is not enabled, as on the F4.
- I2S mode, which is a separate adapter (`I2SAdapterF1`, high density only).
