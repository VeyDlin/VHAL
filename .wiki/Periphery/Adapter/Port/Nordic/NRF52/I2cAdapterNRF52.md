# I2cAdapterNRF52

The [I2C adapter](../../../I2cAdapter.md) on the nRF52840 TWIM peripheral (I2C master with EasyDMA). Master only: slave mode returns `notSupported`.

Header: `#include <Adapter/Port/Nordic/NRF52/I2cAdapterNRF52.h>`

Class: `I2cAdapterNRF52`. Alias: `AI2c`. The constructor takes the peripheral (`NRF_TWIM0` or `NRF_TWIM1`) and the pins, as pin numbers (port * 32 + pin):

```cpp
I2cAdapterNRF52 i2c(NRF_TWIM0, I2cAdapterNRF52::Pins{ .scl = 17, .sda = 20 });
```

## Instances and the shared IDs

| Instance | Base address | Shares its register block with | Interrupt line |
|----------|--------------|--------------------------------|----------------|
| `NRF_TWIM0` | 0x40003000 | `NRF_SPIM0`, `NRF_SPIS0`, `NRF_TWIS0` | `SPI0_SPIM0_SPIS0_TWI0_TWIM0_TWIS0_IRQn`, IRQ 3 (`nrf52840.h` line 88) |
| `NRF_TWIM1` | 0x40004000 | `NRF_SPIM1`, `NRF_SPIS1`, `NRF_TWIS1` | `SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQn`, IRQ 4 (line 89) |

The base addresses are `nrf52840.h` lines 3000 to 3003 and 3008 to 3009. The startup file names the vectors `SPI0_SPIM0_SPIS0_TWI0_TWIM0_TWIS0_IRQHandler` and `SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler` (`gcc_startup_nrf52840.S` lines 96 and 97, and the IRQ list at lines 419 and 420), the MDK enum order. The board's handler must use the name the startup uses.

**Conflict.** `SPIM0` and `TWIM0` share the register block and the interrupt line, and so do `SPIM1` and `TWIM1`. One instance runs one of its peripherals at a time, so a `SpiAdapterNRF52` on `NRF_SPIM0` and an `I2cAdapterNRF52` on `NRF_TWIM0` cannot both be used. A board's interrupt handler for the line calls the handlers of whichever adapter is in use.

A slave on the same instance as the master is not possible: `TWIS0` shares `TWIM0`'s block, so a test slave sits on the other instance (`TWIS1` with `TWIM0`).

## Pins

`SetParameters()` configures SCL and SDA as inputs with the input buffer connected, the internal pull-up on, and the drive S0D1, which is the open-drain drive of the bus (`nrfx_twim.c` lines 69 to 73 and 210). The MDK describes S0D1 as "standard 0, disconnect 1, normally used for wired-and connections" (`nrf52840_bitfields.h` line 8429).

The pull-ups are the chip's own, and an external bus may need its own. `Pins` take pin numbers; `noPin` is refused.

## Clock

The FREQUENCY register has 100 kHz and 400 kHz for this adapter:

| `Speed` | Result |
|---------|--------|
| `Standard` (100 kHz) | `TWIM_FREQUENCY_FREQUENCY_K100`, 0x01980000 (`nrf52840_bitfields.h` line 16027) |
| `Fast` (400 kHz) | `TWIM_FREQUENCY_FREQUENCY_K400`, 0x06400000 (line 16029) |
| `Fast`, on a chip with errata 219 | 0x06200000, the value nrfx uses for 400 kHz on that chip (`nrfx_twim.c` lines 165 to 170). The chip is checked with `nrf52_errata_219()`, which reads the FICR (`nrf52_erratas.h` line 11452). The nRF52840 has the erratum present (`nrf52_erratas.h` lines 11435 to 11443), and the variant decides at run time. |
| `Low` (10 kHz), `FastPlus` (1 MHz) | `notSupported`. The register has no such value. |

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Checks the options, then disables the peripheral, sets the pins and the clock, and enables it. A refused call keeps the previous parameters. |
| `WriteArray`, `Write`, `WriteByteArray` | Blocking. The register address (one or two bytes, most significant first) is sent before the data, in one transmit. |
| `ReadArray`, `Read`, `ReadByteArray` | Blocking. The address is written, then the read follows after a repeated start (`LASTTX_STARTRX`, `nrf52840_bitfields.h` line 15803), and the last byte is followed by a stop (`LASTRX_STOP`, line 15773). |
| `WriteArrayAsync`, `ReadArrayAsync` | Start the transfer and return. `Await()` waits for the end, which the interrupt signals. The data of a read must be in RAM. |
| `CheckDevice(address, repeat)` | A one-byte read, repeated up to `repeat` times. `ok` when the address acknowledges, `nack` when it does not. |
| `Scan(list, size)` | Probes 0x08 to 0x77 with `CheckDevice` and lists the addresses that acknowledge. |
| `IrqEventHandler()`, `IrqErrorHandler()` | The end of an asynchronous transfer, and its error. |
| `Deinitialization()` | Stops and disables the peripheral. The pins stay as they are configured. |

### Buffers and sizes

The buffers must be in RAM (`nrf_common.h` lines 322 to 341). A transfer that needs a copy goes through a 512-byte bounce buffer: a write with an address (the address and the data form one transmit), and a read whose buffer is outside RAM. A transfer that does not fit in the bounce buffer returns `invalidParameter`. A count is at most 0xFFFF bytes, the 16-bit MAXCNT (`nrf52840_bitfields.h` lines 16042 and 16072). A device address is seven bits (the ADDRESS register, line 16096), so 10-bit addressing is `notSupported`.

## Errors

ERRORSRC reports the address NACK (ANACK, bit 1), the data NACK (DNACK, bit 2), and the overrun (bit 0) (`nrf52840_bitfields.h` lines 15961 to 15974). The flags are cleared by writing them back (`nrf_twim.h` lines 992 to 998). A NACK returns `nack`; the other errors return `error`. Each error bit is reported through `onError` as `AcknowledgeFailure` (the NACKs) or `OverUnderRun` (the overrun).

## Not supported

- Slave mode: this is the master only. The slave is [I2cSlaveAdapterNRF52](I2cSlaveAdapterNRF52.md) on TWIS. `SetParameters()` returns `notSupported` for the slave mode, and `StartSlaveListen()` and `StopSlaveListen()` are the base's `notSupported`.
- 10-bit addressing, the 16/9 duty cycle, the analog and digital input filters (the TWIM has no filter), and clock stretching off (the master always stretches).
- The 10 kHz and 1 MHz clocks.
- `CheckDeviceAsync()` and `ScanAsync()` return `notSupported`.
- The rise and fall times are not written: the TWIM has no register for them.

## Errata

The MDK's erratum 109 is for the nRF52832 only: `NRF52_ERRATA_109_PRESENT` is set for that chip (`nrf52_erratas.h` lines 5555 to 5571), and nrfx's repeated-transfer workaround (`nrfx_twim.c` lines 283 and 603) is keyed to it. No workaround is coded here. Errata 219 is handled as above.

## Self-test

`NRF52840UartI2cTest` (`.demo/NRF52840`, `Application/DemoUartI2cTest`) runs the I2C tests over RTT. The master is `NRF_TWIM0` on P0.17 (SCL) and P0.20 (SDA). The slave is `NRF_TWIS1`, on P0.22 (SCL) and P0.24 (SDA). **The slave pins are not the master pins.** Two jumpers are needed: P0.22 to P0.17, and P0.24 to P0.20. A pad has one peripheral signal, and the MDK and nrfx do not describe two peripherals driving one pad, so the test does not rely on that.

The slave is interrupt-driven, as nrfx's TWIS driver is: on a write it prepares the receive buffer, and on a read it prepares the transmit buffer. The master polls, so the slave's interrupt runs during the master's wait.

The steps, at 100 kHz and again at 400 kHz:

- a write of four bytes with a one-byte register address; the slave's record is checked;
- a read of four bytes with the register address, with the repeated start;
- a 255-byte write and a 255-byte read.

Also: a probe of the slave address (`ok`), a probe of an absent address (`nack`), a write to an absent address (`nack`), and the refusals (slave mode, 10-bit addressing, the 1 MHz clock).

A read with no register address is not in the test: the public read calls always send an address, so a read without one cannot be reached through the contract.
