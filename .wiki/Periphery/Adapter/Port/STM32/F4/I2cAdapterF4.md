# I2cAdapterF4

The [I2C adapter](../../../I2cAdapter.md) on the STM32F4 I2C peripheral (I2C v1). It is an I2C master: blocking and interrupt-driven register reads and writes, and a bus scan. It is also a 7-bit slave, with the callbacks and the hold described under "Slave mode".

Header: `#include <Adapter/Port/STM32/F4/I2cAdapterF4.h>`

Class: `I2cAdapterF4`. Alias: `AI2c`. The constructor takes the peripheral handle (`I2C1`, `I2C2`, ...) and the bus clock in hertz. The bus clock is not used: the speed is computed by the LL driver from the APB1 clock.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Speed `Low`, `Standard` (run at 88 kHz, ES0287 2.9.4), `Fast`. `DutyCycle::D16_9` is applied. Returns `notSupported` for `FastPlus`, before the parameters are stored and before the user's `beforePeripheryInitialization` runs. Returns `busy` while an asynchronous transfer runs, and keeps the settings it started with. |
| `CheckDevice(addr, repeat)` | Blocking. Retries `repeat` times. Address `0x00` to `0x7F`. |
| `Scan(list, size)` | Blocking. Probes `0x08` to `0x77` only (the others are reserved by UM10204). Stops when `list` is full. |
| `Write`, `WriteArray`, `WriteByteArray` | Blocking. Register address (1 or 2 bytes, high byte first), then data. |
| `Read`, `ReadArray`, `ReadByteArray` | Blocking. Register address (1 or 2 bytes), then a repeated START once the register bytes have left the shift register, then data. Counts 1, 2 and 3 are handled as the reference manual gives. |
| `WriteByteArrayAsync`, `WriteAsync`, `WriteArrayAsync` | Interrupt-driven. Register address, then data, then STOP. |
| `ReadByteArrayAsync`, `ReadAsync`, `ReadArrayAsync` | Interrupt-driven. Register address, repeated START, then data. A size of 0 returns `invalidParameter`. |
| `Await()` | The base adapter's `Await()`: waits until the transfer completes or fails, for at most the `SetTimeout` value. Returns `ok` on completion, `error` on failure and `timeout` when the transfer does not end in time. The state is `volatile`, so every pass sees the end of a transfer the interrupt handlers finish. |
| `IrqEventHandler()`, `IrqErrorHandler()`, `IrqHandler()` | `IrqHandler()` routes an enabled error flag to `IrqErrorHandler()` and everything else to `IrqEventHandler()`. |

An asynchronous transfer ends with the state `ready` (completed) or `error` (failed). The next transfer may start from either state. `Await()` returns right away when the state is `ready` or `error`.

The blocking calls take a register address of 1 or 2 bytes. Other sizes return `invalidParameter`, and nothing is sent.

## Not supported

- Slave mode: 10-bit own addresses, the second own address (OAR2) and the general call. The general call is disabled.
- `CheckDeviceAsync()` and `ScanAsync()` return `notSupported`.
- 10-bit addressing.
- `FastPlus` (1 MHz).
- Asynchronous transfers with a register address longer than 2 bytes (`invalidParameter`), and blocking transfers with a register address of 0 or of more than 2 bytes (`invalidParameter`). An asynchronous read may use a register address of 0 and then starts at once.
- Continuous reception.
- DMA. The `Write` and `Read` paths are all interrupt or polling.

## Interrupts and the BSP

The BSP does the following before the first `SetParameters()`:

- Enables the I2C bus clock and the GPIO alternate function of SCL and SDA, in open-drain mode.
- Enables `I2Cx_EV_IRQn` and `I2Cx_ER_IRQn` in the NVIC, and calls `IrqHandler()` from both vectors.

`IrqHandler()` serves the error vector and the event vector alike. The event handler is called when no error flag is raised with its interrupt enabled. In slave mode `IrqHandler()` reads SR2 before SR1, as the slave branch of `HAL_I2C_EV_IRQHandler` does (`stm32f4xx_hal_i2c.c`), so call the slave through `IrqHandler()`, not `IrqEventHandler()` alone.

## Slave mode

Set `Parameters::mode` to `Slave` and `slaveAddress` to the 7-bit address, then `SetSlaveListen(true)`. `SetSlaveListen(false)` ends the listen. `StartSlaveListen()` returns `noInit` on a port that `SetParameters()` has not configured, and `notSupported` on a master port.

A slave-mode port is not a master. In slave mode (`Parameters::mode` Slave), whatever the listen, hold or replay state, `WriteByteArray()`, `ReadByteArray()`, their asynchronous forms, `CheckDevice()` and `Scan()` return `busy` and start nothing on the bus. `SetSlaveListen(false)` disables the event, buffer and error interrupts in the same critical section that clears the hold and the pending replay, so a `HoldSlave()` in a callback that runs after the stop returns `busy`.

- `onSlaveAddressMatch(isRead)` runs on every match, before any data interrupt is enabled. The direction is SR2 TRA, read when the match is taken: a read is the master reading the slave. Later STOP and AF events keep the direction of their own match, and do not read TRA again.
- `onSlaveRead(data)` runs per received byte (RXNE). `onSlaveWrite()` runs per byte the master reads (TXE).
- `onSlaveStop(wasRead)` and `onSlaveEndTransfer()` run on each STOP. A repeated START gives the next `onSlaveAddressMatch` with no stop before it.
- A master NACK after its last byte of a read raises AF. In slave mode that is the normal end of the read: AF is cleared, no error is raised, `onSlaveStop(true)` and `onSlaveEndTransfer()` run, and the STOP that follows reports nothing more. What is taken from ST's `I2C_Slave_AF` (`stm32f4xx_hal_i2c.c`) is the clear of AF, the flush of DR (`I2C_Flush_DR`) and the end of the transmit with no error. `I2C_ITError` notes that the STOP flag is not set after a NACK. The port deliberately differs from `I2C_Slave_AF` in one way: that function also disables EVT, BUF and ERR and clears ACK, which ends ST's listen. This port disables only BUF, the transfer's data source, and keeps ACK, EVT and ERR on, so the next transaction is served without a re-arm.
- `SetSlaveListen(false)` inside `onSlaveAddressMatch` clears the match's ADDR as it does outside the callback, enables nothing when the callback returns, and leaves the buffer interrupt off until the listen is armed and the next match's callback has returned.
- The own address is written to OAR1 bits 7:1 (`LL_I2C_Init` in `stm32f4xx_ll_i2c.c`, which calls `LL_I2C_SetOwnAddress1`).
- The listen answers the address (ACK) and enables the event and error interrupts. The buffer interrupt is enabled after the address match callback returns, and only when there is no hold.

### Hold

`HoldSlave()` in `onSlaveAddressMatch` keeps SCL stretched after the callback returns. ADDR stays set and neither ITEVTEN nor ITBUFEN is enabled, so no data or event source runs until `ReleaseSlave()`:

- `HoldSlave()` outside the callback returns `busy`. With `clockStretching = false` (NOSTRETCH set by `LL_I2C_DisableClockStretching`) `SupportsSlaveHold()` is false and `HoldSlave()` returns `notSupported`.
- `ReleaseSlave()` clears the hold, sets the replay flag and enables ITEVTEN inside one critical section. The re-enabled interrupt runs the address match a second time with the same direction, so `onSlaveAddressMatch` runs again for the held match. Without a hold it returns `ok` and does nothing.
- An error during a hold or a pending replay (`BERR`, `ARLO`, `OVR`) ends it. The held ADDR is cleared with the SR1 then SR2 sequence, so the match is not replayed, and the next fresh match is served. ST's error treatment reads only SR1 so that SR2 does not clear ADDR (`HAL_I2C_EV_IRQHandler`, slave branch); this port clears it on purpose.
- `SetSlaveListen(false)` during a hold clears the held ADDR, so SCL is released. ST's `HAL_I2C_DisableListen_IT` clears ACK and the EVT and ERR interrupts only, and leaves a pending ADDR alone.
- `SetParameters()` returns `busy` while the listen is armed, a hold is in place or a replay is pending. A listening, held or released bus is not idle.
- `ResetPeripheral()` is not refused by a hold. It ends the hold or a pending replay with no replay (the held ADDR is cleared), then re-arms the listen if it was armed.

### Slave errors

| Flag | Effect in slave mode |
|------|----------------------|
| `BERR` | `MisplacedStartStop` is reported. The transfer is aborted; a hold is ended. The listen stays armed. |
| `ARLO` | `ArbitrationLost` is reported. The transfer is aborted; a hold is ended. |
| `OVR` | `OverUnderRun` is reported. The transfer is aborted; a hold is ended. |
| `AF` | Not an error after a read (see above). After a receive it is cleared and nothing is reported. |

The slave never generates a STOP: the master owns the bus.

## Deinitialization

`Deinitialization()` ends a running transfer first: when the bus is busy it generates a stop condition. It also ends the slave listen, and a held address is released. It then resets its own I2C instance through `LL_I2C_DeInit()`, which touches only this instance's RCC reset bit, and it clears the software state while the parameters are kept. Until the next `SetParameters()` the operations that need the port return `noInit`: `StartSlaveListen()`, `StopSlaveListen()`, `CheckDevice()`, `CheckDeviceAsync()`, `Scan()`, `ScanAsync()` and `ResetPeripheral()`. The clock, the pins and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`. The destructor turns an initialized port off.

## Errors

`onError` receives one `Error` per flag found in an error interrupt:

| Flag | Error | Effect |
|------|-------|--------|
| `BERR` | `MisplacedStartStop` | Only when another error flag is raised with it. A `BERR` alone, in master mode, is spurious (ES0287 2.9.1): the flag is cleared and the transfer goes on, with no error and no STOP. |
| `ARLO` | `ArbitrationLost` | Flag cleared, transfer ends with `error`. No STOP: the bus is released by the hardware. |
| `AF` | `AcknowledgeFailure` | Flag cleared, STOP sent, transfer ends with `error` |
| `OVR` | `OverUnderRun` | Flag cleared, STOP sent, transfer ends with `error` |

A STOP is sent only while a transfer runs, so the bus is not left held after an overrun during a read.

Errata of the F4 (ES0287 Rev 6, section 2.9) that the adapter handles or that the application must handle:
- 2.9.1 spurious bus error: handled as above.
- 2.9.3 START after a misplaced STOP: call `ResetPeripheral()` after the `MisplacedStartStop` error. It pulses the software reset and reprograms the parameters, and returns `busy` during a master transfer or inside `onSlaveAddressMatch`. In slave mode no transfer is busy, so a reset cuts a transfer in flight with no callbacks. A held or replay-pending slave ends with no replay, and an armed listen is re-armed after the reset.
- 2.9.4 Tsu;sta at 88 to 100 kHz in standard mode: handled by the 88 kHz limit.
- 2.9.2 SMBus, 2.9.6 rise time above VDD+0.3/0.7: duties of the application and the board.
- 2.9.5 tVD;DAT with NOSTRETCH in target transmit: a slave without clock stretching (`clockStretching = false`) is accepted and has no hold, since NOSTRETCH is set (`LL_I2C_DisableClockStretching`, stm32f4xx_ll_i2c.h). The transmitter has to load each byte in time, as the bus does not wait for it.

The blocking calls return `error` or `timeout` as before, and use the timeout set with `SetTimeout()`.

## Callbacks

| Callback | When |
|----------|------|
| `onComplete` | An asynchronous transfer completed. Called after the state is set to ready. |
| `onError` | An error flag was served (see above). |
