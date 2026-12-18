# I2cAdapterF1

The [I2C adapter](../../../I2cAdapter.md) on the STM32F1 I2C1 and I2C2 peripherals (I2C v1, RM0008 chapter 26), in master mode, and in slave mode with clock stretching (see "Slave mode").

Header: `#include <Adapter/Port/STM32/F1/I2cAdapterF1.h>`

Class: `I2cAdapterF1`. Alias: `AI2c`. The class is standalone: it has its own copy of the transfers, the interrupt state machine and the timeouts, separate from the F4 copy, so each family is edited on its own.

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
| 2.8.7 Analog filter holds a line low, BUSY stuck | Master mode cannot start after reset | `RecoverBus(scl, sda)` drives SCL and SDA by hand in the order of the erratum (steps 1 to 15), then pulses the software reset. Returns `error` if a line does not follow, and leaves the peripheral disabled. A slave hold or pending replay ends first, with no replay, and an armed slave listen is armed again afterwards (ACK, ITEVTEN, ITERREN; not ITBUFEN). It returns `busy` only while a transfer runs or inside `onSlaveAddressMatch`. |
| 2.8.4 Misplaced STOP | After a void message the peripheral cannot send a START | `ResetPeripheral()` pulses SWRST. The application calls it after its own timeout on the START, as the erratum asks. It refuses while a master transfer runs or inside `onSlaveAddressMatch`. In slave mode no transfer is busy, so a reset cuts a transfer in flight with no callbacks, and re-arms the listen. A slave hold or pending replay ends first, with no replay, and an armed slave listen is armed again afterwards (ACK, ITEVTEN, ITERREN; not ITBUFEN), so the application does not call `SetSlaveListen()` again. The adapter does not time out on its own. |
| 2.8.6 tVD;DAT in slave transmit with NOSTRETCH | Slave transmit timing is violated when clock stretching is off | A slave with `clockStretching = false` is refused by `SetParameters()` with `notSupported`, and nothing is set up. A slave with clock stretching is supported (see "Slave mode"). |

The same items have the following numbers in the high-density sheet (ES0340 Rev 17, table of contents) and the connectivity sheet (ES022 Rev 11, saved as `es0119.txt`): 2.8.1 and 2.8.2 are ES0340 2.9.1 and 2.9.2 and ES022 2.8.1 and 2.8.2; 2.8.3 is ES0340 2.9.3 and ES022 2.8.3; 2.8.4 is ES0340 2.9.4 and ES022 2.8.4; 2.8.5 is ES0340 2.9.5 and ES022 2.8.5; 2.8.6 is ES0340 2.9.6 and ES022 2.8.6; 2.8.7 (analog filter) is ES0340 2.9.7 and ES022 2.8.7. The three sheets describe the same items, and the adapter applies the workarounds above to every part.

## BSP and application duties (not enforced by the adapter)

- 2.8.1 (events handled late) and 2.8.2 (data N-1 read after STOP in master receive): the erratum asks for DMA, or for the I2C interrupts at the highest priority so that the events are served before the next byte. Give the I2C vectors the highest priority. A slave depends on this too: a late event is a late byte.
- 2.8.3 SMBus: the peripheral does not NACK an invalid byte. Use a higher layer (the SMBAL pin or the ARA) to check writes.
- 2.3.6: I2C2 shares its SMBA pin with SPI2_NSS and USART3_CK. Do not clock I2C2 with SPI2 or USART3 unless the erratum's conditions hold (SPI2 master with software NSS, or USART3 not synchronous).
- 2.3.7: I2C1 with SPI1 remapped in master mode conflicts on PB5. Do not use the remapped SPI1 in master mode with I2C1, and keep I2C1 clock off while SPI1 is remapped.
- 2.3.8: I2C1 with TIM3_CH2 remapped conflicts on PB5. TIM3_CH2 is input only in that case.

## Slave mode

Set `Parameters::mode` to `Slave` and `slaveAddress` to the 7-bit address, with clock stretching on, then `SetSlaveListen(true)`. `SetSlaveListen(false)` ends the listen. A slave without clock stretching is refused by `SetParameters()` with `notSupported`, because of ES096 2.8.6 (NOSTRETCH breaks the slave's transmit timing, tVD;DAT).

- `onSlaveAddressMatch(isRead)` runs on every match, before any data interrupt is enabled. The direction is SR2 TRA, read when the match is taken: a read is the master reading the slave. Later STOP and AF events keep the direction of their own match, and do not read TRA again.
- `onSlaveRead(data)` runs per received byte (RXNE). `onSlaveWrite()` runs per byte the master reads (TXE).
- `onSlaveStop(wasRead)` and `onSlaveEndTransfer()` run on each STOP. A repeated START gives the next `onSlaveAddressMatch` with no stop before it.
- A master NACK after its last byte of a read raises AF. In slave mode that is the normal end of the read: AF is cleared, no error is raised, `onSlaveStop(true)` and `onSlaveEndTransfer()` run, and the STOP that follows reports nothing more. What is taken from ST's `I2C_Slave_AF` (`stm32f1xx_hal_i2c.c`) is the clear of AF, the flush of DR (`I2C_Flush_DR`) and the end of the transmit with no error. The port deliberately differs from `I2C_Slave_AF` in one way: that function also disables EVT, BUF and ERR and clears ACK, which ends ST's listen. This port disables only BUF, the transfer's data source, and keeps ACK, EVT and ERR on, so the next transaction is served without a re-arm.
- `SetSlaveListen(false)` inside `onSlaveAddressMatch` clears the match's ADDR as it does outside the callback, enables nothing when the callback returns, and leaves the buffer interrupt off until the listen is armed and the next match's callback has returned. A `HoldSlave()` after that stop in the same callback returns `busy`, so no hold is left.
- The own address is written to OAR1 bits 7:1 (`LL_I2C_Init` in `stm32f1xx_ll_i2c.c`, which calls `LL_I2C_SetOwnAddress1`).
- The listen answers the address (ACK) and enables the event and error interrupts. The buffer interrupt is enabled after the address match callback returns, and only when there is no hold. `StartSlaveListen()` returns `noInit` on a port that is not initialized, and `notSupported` on a master port.
- A slave-mode port is not a master. In slave mode (`Parameters::mode` Slave), whatever the listen, hold or replay state, `WriteByteArray()`, `ReadByteArray()`, their asynchronous forms, `CheckDevice()` and `Scan()` return `busy` and start nothing on the bus. The master's interrupt path does not run for the slave's events, so a master start would share them.
- `StopSlaveListen()` disables the event, buffer and error interrupts in the same critical section that clears the hold and the pending replay. An event that runs after the stop finds the listen stopped and runs no callback, so a `HoldSlave()` in such a callback returns `busy`.

### Hold

`HoldSlave()` in `onSlaveAddressMatch` keeps SCL stretched after the callback returns. ADDR stays set and neither ITEVTEN nor ITBUFEN is enabled, so no data or event source runs until `ReleaseSlave()`:

- `HoldSlave()` outside the callback returns `busy`.
- `ReleaseSlave()` clears the hold, sets the replay flag and enables ITEVTEN inside one critical section. The re-enabled interrupt runs the address match a second time with the same direction, so `onSlaveAddressMatch` runs again for the held match, and the callback can hold it again. Without a hold it returns `ok` and does nothing.
- An error during a hold or a pending replay (`BERR`, `ARLO`, `OVR`) ends it. The held ADDR is cleared with the SR1 then SR2 sequence, so the match is not replayed, and the next fresh match is served. ST's error treatment reads only SR1 so that SR2 does not clear ADDR (`HAL_I2C_EV_IRQHandler`, slave branch); this port clears it on purpose.
- `StopSlaveListen()` during a hold clears the held ADDR, so SCL is released. ST's `HAL_I2C_DisableListen_IT` clears ACK and the EVT and ERR interrupts only, and leaves a pending ADDR alone.
- `SetParameters()` returns `busy` while the listen is armed, a hold is set or a replay is pending. A listening, held or replaying bus is not idle.
- `ResetPeripheral()` and `RecoverBus()` end a hold or a pending replay with no replay (the held ADDR is cleared), then re-arm the listen if it was armed. They are not refused by a hold.

### Slave errors

| Flag | Effect in slave mode |
|------|----------------------|
| `BERR` | `MisplacedStartStop` is reported. The transfer is aborted; a hold is ended. The listen stays armed. |
| `ARLO` | `ArbitrationLost` is reported. The transfer is aborted; a hold is ended. |
| `OVR` | `OverUnderRun` is reported. The transfer is aborted; a hold is ended. |
| `AF` | Not an error after a read (see above). After a receive it is cleared and nothing is reported. |

The slave never generates a STOP: the master owns the bus.

## Deinitialization

`Deinitialization()` ends a running transfer first: when the bus is busy it generates a stop condition, and the interrupts of the transfer are disabled. It also ends the slave listen, so a held address is released. It then clears the software state and resets its own I2C instance through `LL_I2C_DeInit()`, which pulses only this instance's RCC reset bit, and the parameters are kept. The SCL and SDA pins are not changed by the call. Until the next `SetParameters()` the operations that need the port return `noInit`: `StartSlaveListen()`, `StopSlaveListen()`, `CheckDevice()`, `CheckDeviceAsync()`, `Scan()`, `ScanAsync()`, `ResetPeripheral()`, `RecoverBus()` and the byte-array reads and writes, synchronous and asynchronous. The clock, the pins and the NVIC lines stay with the BSP's `afterPeripheryDeinitialization`. The destructor turns an initialized port off.

## Not supported

- 10-bit addressing, FastPlus (1 MHz; the F1 I2C v1 is limited to 400 kHz), asynchronous `CheckDevice()` and `ScanAsync()`, continuous reception (as the shared adapter), and a slave without clock stretching (ES096 2.8.6).
