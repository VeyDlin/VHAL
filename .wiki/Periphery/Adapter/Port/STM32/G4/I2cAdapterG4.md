# I2cAdapterG4

The [I2C adapter](../../../I2cAdapter.md) of the STM32G4, the I2C v2 peripheral (RM0440, the I2C section). The register code is in `Periphery/Adapter/Port/STM32/G4/I2cAdapterG4.h`, with the timing in `G4/I2cTimingG4.h`. The family constant is the analog filter delay tAF of the part: 50 ns to 90 ns (STM32G431 datasheet, Table 82).

Header: `#include <Adapter/Port/STM32/G4/I2cAdapterG4.h>`

## BSP Duties

The adapter does not enable the peripheral clock, select the kernel clock or set the pins. The BSP does these before `SetParameters()`:

- Kernel clock: select the I2C kernel clock in RCC and pass its frequency as the adapter's `busClockHz`. The timing is computed for that frequency. HSI16 (16 MHz) is the default.
- Peripheral clock: enable the I2C clock in RCC.
- Pins: SCL and SDA in alternate-function open-drain mode, with external pull-ups.
- Interrupts: enable the `I2C_EV` and `I2C_ER` vectors. One vector that calls `IrqHandler()` also works: it dispatches to `IrqErrorHandler()` on BERR, ARLO or OVR, and to `IrqEventHandler()` otherwise.

## Timing Rule

`TIMINGR` is computed, not tabled. `I2cTimingG4::Compute` takes the kernel clock, the speed, the analog filter flag and the digital filter (DNF, 0 to 15), and returns the smallest prescaler whose value meets every condition.

- Bus limits: UM10204 Rev 7.0, Table 10 for tLOW, tHIGH, tSU;DAT and tVD;DAT (Standard: 4.7 us, 4.0 us, 250 ns, 3.45 us; Fast: 1.3 us, 0.6 us, 100 ns, 0.9 us). tr and tf are 1000 ns and 300 ns for Standard, and 300 ns and 300 ns for Fast. tHD;DAT has a minimum of 0.
- Formulas: RM0444 section 32.4.9 for SCLL and SCLH, and section 32.4.5 for SDADEL and SCLDEL (the I2C v2 formulas, shared with the G0).
- Filter delays: the analog filter delay tAF applies when the analog filter is on, with the G4 range of 50 ns to 90 ns. The digital filter delay, DNF times tI2CCLK, always applies.
- Synchronisation: each SCL edge takes two I2CCLK, plus tAF (rounded down) and DNF I2CCLK. The period is at least 1 / speed.
- `SetParameters()` returns `ResultStatus::notSupported` when no prescaler meets every condition. At 16 MHz Fast mode with DNF 15 this happens: the digital filter (about 1.19 us) leaves no SDADEL value inside tVD;DAT.
- The host tests check the rule for every whole-MHz clock from 4 to 170 MHz, Standard and Fast, with the analog filter on and off, and DNF 0, 3 and 15.

## Slave Hold

`SupportsSlaveHold()` is `clockStretching`. With stretching off the port has no hold: `HoldSlave()` returns `notSupported`, inside the callback and outside it.

- `HoldSlave()` inside `onSlaveAddressMatch` leaves ADDR set and clears ADDRIE, TXIE and RXIE, so the peripheral holds SCL low after the callback. During a hold ADDRIE, TXIE and RXIE are off, while NACK, ERR and STOP stay on (the listen enables them), and ERR is what ends a hold. No data interrupt runs until `ReleaseSlave()`; the address match is not run again. Nothing is acknowledged past the address until the transfer goes on.
- A bus error, arbitration loss or overrun during a hold ends it: the flags are cleared, the held match's ADDR is cleared (so the re-armed ADDRIE does not replay the aborted match), and ADDRIE is set again, so the next match is served. `ReleaseSlave()` after that returns `ok` and does nothing.
- `ReleaseSlave()` sets ADDRIE again. The pending ADDR fires the interrupt, and `onSlaveAddressMatch` runs a second time for the same match, with ADDR cleared after it returns, unless that call holds again.
- `ReleaseSlave()` outside a held transfer returns `ok` and does nothing. `HoldSlave()` outside the callback returns `busy` on a port that stretches.
- `SetSlaveListen(false)` in slave mode, held or not, resets PE. A held transfer ends with the listen. The reset is the adapter's own sequence, not ST's (STM32Cube's `LL_I2C_Init` has no read-back; it is a Disable, a set and an Enable, `stm32g4xx_ll_i2c.c:160`, `:177`). The sequence is `LL_I2C_Disable`, then `LL_I2C_IsEnabled` read back until it reads 0 (at most 8 reads, then `error`), then `LL_I2C_Enable`. The `LL_I2C_Disable` note in `stm32g4xx_ll_i2c.h:438` says PE = 0 releases SCL and SDA and resets the status bits, and that PE must stay low for at least 3 APB clock cycles. A read of 0 shows that the bit has cleared; the 3-cycle minimum is not measured. A `ReleaseSlave()` after that returns `ok` and does not re-arm ADDRIE.
- If PE still reads set after the 8 reads, `SetSlaveListen(false)` returns `error` before `LL_I2C_Enable`. PE and ADDR stay set, and SCL stays low. The only recovery is `Deinitialization()`, which resets the peripheral through its APB1 reset bit (`LL_I2C_DeInit`).
- The hold flags are volatile: the interrupt sets them and a thread clears them in `ReleaseSlave()` and `SetSlaveListen(false)`, each inside a critical section.
- The callback order is the one in [I2cAdapter](../../../I2cAdapter.md#callback-order). A repeated START gives the next `onSlaveAddressMatch` with no `onSlaveStop` before it.

## Stopping the Listen

- `SetSlaveListen(false)` on a port that is not listening touches nothing and returns `ok`.
- Every stop in slave mode resets PE, as in [Slave Hold](#slave-hold). PE = 0 clears the pending STOPF and RXNE and the ADDR, so an RXDR byte not yet read cannot keep SCL stretched, and a master cannot clock on into a slave that no longer services RXNE. A stop from a thread mid-write therefore cuts the transfer with no Stop and no EndTransfer.
- A stop inside `onSlaveAddressMatch` leaves nothing armed: the PE reset runs inside the callback, and the match step enables nothing after it. No later interrupt calls a callback, so `onSlaveRead`, `onSlaveWrite`, `onSlaveStop` and `onSlaveEndTransfer` stay silent until the listen is started again.
- A transfer is open from its address match until its Stop or an error ends it. An error ends it with no Stop and no EndTransfer. A STOPF that follows an error only clears its flag (ruling 35).
- While the listen is armed, `SetParameters` returns `busy`, and every master call returns `busy` in slave mode. The rules are in the [contract](../../../I2cAdapter.md#contract).

## Deinitialization

`Deinitialization()` ends the transfer, turns off the interrupts the adapter enabled, and resets the instance with `LL_I2C_DeInit()`. The instance has its own reset bit, which `LL_I2C_DeInit()` pulses alone (the vendor's `stm32g4xx_ll_i2c.c`), so no other peripheral is reset. The reset does not send a STOP: a transfer that was running leaves the bus as the device left it, and the BSP's bus recovery applies. The stored parameters and the callbacks are kept.

- `beforePeripheryDeinitialization` runs first. A non-`ok` status is returned with nothing changed.
- `afterPeripheryDeinitialization` runs last, after the state is `deinitialized`. Its status is returned, and the instance stays reset.
- When `LL_I2C_DeInit()` returns error, the call returns `error` and the state stays initialized.
- After a successful call, `CheckDevice()`, `Scan()`, the blocking and asynchronous transfers, `Await()` and `SetSlaveListen()` return `noInit` until the next successful `SetParameters()`. A `SetParameters()` that fails leaves the adapter refused.
- The destructor calls `Deinitialization()` when the adapter is initialized.

## Not Supported

- `CheckDeviceAsync` and `ScanAsync` return `ResultStatus::notSupported`. The blocking `CheckDevice` and `Scan` are supported.
- 10-bit addressing.
- FastPlus (1 MHz). The timing rule does not cover that speed.
- SMBus features (timeouts, alert line, packet error checking).
