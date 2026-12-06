# I2SAdapterF1

The [I2S adapter](../../../I2SAdapter.md) on the STM32F1 I2S block (RM0008 section 25). The I2S block is the SPI2 or SPI3 block in I2S mode, so one instance serves either the I2S adapter or the SPI adapter, never both at once (see "Sharing the SPI block" below). The block exists on the high-density and connectivity-line parts only. The adapter is compiled only where `VHAL_STM32_F1_I2S` and the `SPI_I2S_SUPPORT` macro of the part are both defined, so a part without the block does not get it.

Header: `#include <Adapter/Port/STM32/F1/I2SAdapterF1.h>`

Class: `I2SAdapterF1`. Alias: `AI2S`. The constructor takes the SPI handle (`SPI2` or `SPI3`) and the bus clock in hertz. Any other handle is refused with `notSupported`.

## What the BSP must do

- Enable the instance clock (RCC_APB1ENR SPI2EN or SPI3EN) before the first `SetParameters()`. The adapter does not check it, as the F1 SPI adapter does not.
- Choose the I2S clock and pass its frequency to the constructor, or to the bus clock of the instance. On the high-density parts that is the system clock. On the connectivity line the BSP may take it from PLL3 through RCC_CFGR2 (I2S2SRC, I2S3SRC) instead. The adapter does not change the RCC clock tree, and PLL3 does not exist on the high-density parts. Master mode needs the clock. Slave mode accepts 0.
- Route SCK, WS, SD and MCK through AFIO. The F1 has no alternate-function numbers. The pins are chosen by the remap bits, and the GPIO adapter's mode must be alternate-function push-pull.
- Enable the SPI2 or SPI3 interrupt in the NVIC, and call `IrqHandler()` from that handler.
- Give the slave WS line its level before the I2S is enabled, as the errata below asks.

## Sharing the SPI block

The I2S block and the SPI block are the same hardware. The F4 port has no check of this. The F1 port adds one in both directions, both on the hardware state:

- The I2S adapter refuses to start (`busy`) while the block is enabled in SPI mode: SPE set and I2SMOD clear.
- The SPI adapter refuses to start (`busy`) while I2SMOD is set, that is, while the block is in I2S mode, whether or not it is enabled.

Neither check keeps state of its own, so a reset clears both. A block that is in I2S mode stays out of the SPI adapter until a reset, because the adapter has no way to return it to SPI mode. Use one adapter per instance.

## Parameters and refusals

| Request | Result | Reason |
|---------|--------|--------|
| `Direction::TxRx` | `notSupported` | The F1 has no I2Sext block, so there is no full duplex. |
| `Standard::PDM` | `notSupported` | The F1 has no PDM block. |
| slot count other than 2, or mono active slots | `notSupported` | The block carries two channels. |
| Master, `Standard::PCMLong`, `DataFormat::B16Extended` | `notSupported` | ES0340 2.12.1, ES022 2.11.1 (below). |
| Any handle other than SPI2 or SPI3 | `notSupported` | The block is on these two instances only. |
| Master with a bus clock of 0 | `notReady` | The divider needs the clock. |
| Divider outside 4 to 511 | `invalidParameter` | The rate cannot be made from this clock. |
| SPI block enabled in SPI mode | `busy` | The SPI adapter owns the block. |

A refused `SetParameters()` restores the previous set, so `GetParameters()` still reports it, and the I2S registers are not written.

## Clock divider

The divider is `round(busClock / (frame bits x sample rate x MCK factor))`, with frame bits 32 for the I2S standards and 16 for PCM at 16-bit data (64 and 32 at 32-bit data), and the MCK factor 8 at 16-bit channels or 4 at 32-bit channels when MCK is on, and 1 when it is off. The divider is written as I2SDIV and ODD, with divider = 2 x I2SDIV + ODD. The arithmetic is the ST HAL's, as on the F4.

## What works

- Sync transmit and receive, with timeouts (`SetTimeout()`), and async and circular transfers by interrupt. The interrupt model is the F4 one: `TxHalfComplete`, `TxComplete`, `RxHalfComplete`, `RxComplete`, and the underrun and overrun errors.
- A 16-bit sample is one word. A 24-bit or 32-bit sample is two words, in buffer order. Async and circular sizes must cover whole frames in both halves.
- Master and slave, Philips, MSB, LSB and PCM (short and long), clock polarity, and MCK output in master mode.

## Errata

The numbers are those of each sheet's table of contents: ES0340 Rev 17 (high density, STM32F103xE) and ES022 Rev 11 (connectivity line, saved as `es0119.txt`). The I2S items are the same in both sheets, except where a row says otherwise.

- WS in PCM long with 16-bit data extended to 32 bits (ES0340 2.12.1, ES022 2.11.1): a master generates WS every 16 bits. Refused for a master, as the table above shows. The non-extended format is accepted.
- Slave WS level when the I2S is enabled (ES0340 2.12.2, ES022 2.11.2): if the I2S is enabled while the master already runs the clock, with WS at the wrong level, the slave starts at once and stays out of step. The BSP enables the slave I2S when the master holds WS high for the I2S (Philips) protocol, and low for MSB or LSB justified.
- Slave desynchronisation after glitches (ES0340 2.12.3, ES022 2.11.3): no error is reported. The BSP can watch WS through its EXTI line and the clock through an input capture, and disable and enable the I2S to resynchronise. The adapter does not do this.
- SPI3 as an I2S slave, Philips or PCM (ES0340 2.11.1; the connectivity sheet has no such item): on high-density parts, WS can arrive too early, and the first samples can be lost or shifted. The timing depends on the master, so the adapter does not refuse the standard, and it has no part gate. MSB or LSB justified avoids the erratum: choose one of those on SPI3 as a slave.
- SPI2 as an I2S slave, transmit or full duplex (ES0340 2.11.3; the connectivity sheet has no such item): the TXE flag can go high twice before RXNE, so a word can be lost. The erratum's workaround is for the master to stop the clock for every transfer, with no DMA. The adapter cannot see the master's clock, so the BSP must keep to it on a high-density part. Slave receive without CRC is not affected.
- GPIO pin conflict of I2S2 with USART3 (ES0340 2.3.12, ES022 2.3.5): see `GPIOAdapterF1.md`. With I2S2 used before, PB12 conflicts with USART3_CK, so the I2S2 clock must be off and SPI2 reset before USART3 runs synchronously.
- SPI CRC items (ES0340 2.11.2 and 2.11.4, ES022 2.10.1 and 2.10.2): not reached, because the I2S path has no CRC.

## DMA

The adapter is interrupt driven, as the F4 one is, and it does not use DMA. A BSP that adds DMA takes the channels of the I2S requests from the RM0008 DMA request tables, and the errata of the DMA page apply.

## Deinitialization

`Deinitialization()` ends the transfers of both directions, clears the interrupt enables of the block and disables the I2S. It then resets the SPI block of this I2S through `LL_I2S_DeInit()`, which calls `LL_SPI_DeInit()` and pulses only that block's own RCC reset bit (APB1 for SPI2 and SPI3). The block is the one the SPI adapter uses too, so the reset is refused with `busy` while the block is enabled in SPI mode (`SPE` set and `I2SMOD` clear): the SPI adapter owns it then, and the SPI adapter's `Deinitialization()` runs first. An I2S that was never given a block returns `notReady`. The clock, the pins and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`. Until the next `SetParameters()` every transfer and stop call returns `noInit`. The destructor turns an initialized I2S off.

## Not supported

- Full duplex (`Direction::TxRx`), PDM, TDM and mono, and any slot count other than two.
- Clock selection in RCC. The clock is the one the constructor is given.
- DMA transfers in this adapter.
- `TransmitReceive()` and its async form: `notSupported`.

## Size

The size probe is `size/SizeI2sF1.cpp`, built for the Cortex-M3 of the F103 high-density part (`STM32F103xE`) at `-Os` with the CMSIS headers of the part. It calls the members of both SPI2 and SPI3 instances. The text, data and bss of the object:

| Object | text | data | bss |
|--------|------|------|-----|
| `SizeI2sF1.o` | 3054 | 4 | 304 |
