# SPIAdapterF1

The [SPI adapter](../../../SPIAdapter.md) on the STM32F1 SPI1, SPI2 and SPI3 peripherals (SPI v1), master or slave, 8-bit frames.

Header: `#include <Adapter/Port/STM32/F1/SPIAdapterF1.h>`

Class: `SPIAdapterF1`. Alias: `ASPI`. The class is standalone: it has its own copy of the transfers, the waits, the interrupts and the clock choice, separate from the F4 copy, so each family is edited on its own.

## What the BSP must do

- Enable the instance clock before `SetParameters()`. SPI1 is on APB2; SPI2 and SPI3 are on APB1.
- Configure the pins with the GPIO adapter: SPI1 PA4 (NSS), PA5 (SCK), PA6 (MISO), PA7 (MOSI) by default, and `SPI1_REMAP` moves them to PA15, PB3, PB4 and PB5 (RM0008, section 9.3, AFIO_MAPR). SPI3 has its own remap. The pins are set with `AlternateInit()` with `alternate` zero.
- Forward `SPIx_IRQn` to `IrqHandler()`.
- Pass the bus clock (the APB clock the instance is on) to the constructor, or the clock of the prescaler is unknown.

## What works

The methods are `SetParameters()`, the blocking and asynchronous writes, reads and full-duplex transfers, continuous receive, the aborts and the error callback. Each is as on the F4 (see SPIAdapterF4.md). The error flags are `OVR` and `MODF`, and `CRCERR` is cleared without a report.

## Deinitialization

`Deinitialization()` aborts the frame stream in both directions, then resets this SPI alone through its own RCC reset bit (`LL_SPI_DeInit()`, APB2 for SPI1 and APB1 for SPI2 and SPI3). The chip select pin, which `SetParameters()` configured as a GPIO output, is left as it is, and so are the clock and the NVIC line, which stay with the BSP's `afterPeripheryDeinitialization`. An SPI whose block the I2S adapter owns (`I2SMOD` set in `I2SCFGR`) returns `busy`, as `SetParameters()` does; the I2S adapter's `Deinitialization()` runs first. A failed reset returns `error`, and the port stays initialized. The destructor turns an initialized port off.

## Not supported

- The TI frame format. The F1 SPI has no TI protocol setting and no frame-format error flag (RM0008, SPI chapter), so the F1 adapter neither sets a protocol nor reports `FrameFormat`.
- Continuous transmit: `SetContinuousAsyncTxMode(true)` returns `notSupported`.
- CRC. The CRC is not enabled, as on the F4.
- I2S mode, which is a separate adapter (`I2SAdapterF1`, high density only). The two share the block: `SetParameters()` returns busy while I2SMOD is set, that is, while the I2S adapter has put the instance in I2S mode. A reset clears it. See `I2SAdapterF1.md`.

## Errata

The numbers are those of each sheet's table of contents: ES096 Rev 15 (medium density, the reference set), ES0340 Rev 17 (high density, STM32F103xE) and ES022 Rev 11 (connectivity line, saved as `es0119.txt`).

- CRC with the NSS line (ES096 2.10.1, ES0340 2.11.2, ES022 2.10.1) and CRC with a DMA channel shared by another peripheral (ES096 2.10.2, ES0340 2.11.4, ES022 2.10.2): not reached. The adapter never enables CRC (`CRCCalculation` is disabled in `Initialization()`).
- SPI2 in slave mode, transmit or full duplex, on high-density parts (ES0340 2.11.3, STM32F103xE only): the TXE flag can go high twice before RXNE, so a byte is lost, and with CRC the same. The erratum's workaround is for the master to stop the clock for every transfer, and not to use DMA. The adapter cannot see the master's clock. A BSP on an F103xE that uses SPI2 as a slave for transmit must hold to that workaround. Slave receive without CRC is not affected.
- SPI3 in I2S slave mode (ES0340 2.11.1): applies to I2S, not to SPI mode. See `I2SAdapterF1.md`.
