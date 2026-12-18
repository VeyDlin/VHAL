# I2cSlaveAdapterNRF52

The [I2C adapter](../../../I2cAdapter.md) in slave mode on the nRF52840 TWIS peripheral (I2C slave with EasyDMA). The master is [I2cAdapterNRF52](I2cAdapterNRF52.md), on TWIM. The two are separate classes, because an instance runs one of them at a time.

Header: `#include <Adapter/Port/Nordic/NRF52/I2cSlaveAdapterNRF52.h>`

Class: `I2cSlaveAdapterNRF52`. The constructor takes the peripheral (`NRF_TWIS0` or `NRF_TWIS1`) and the pins, as pin numbers (port * 32 + pin):

```cpp
I2cSlaveAdapterNRF52 slave(NRF_TWIS1, I2cSlaveAdapterNRF52::Pins{ .scl = 17, .sda = 20 });
```

## Instances and the shared IDs

| Instance | Base address | Shares its register block with | Interrupt line |
|----------|--------------|--------------------------------|----------------|
| `NRF_TWIS0` | 0x40003000 | `NRF_TWIM0`, `NRF_SPIM0`, `NRF_SPIS0` | `SPI0_SPIM0_SPIS0_TWI0_TWIM0_TWIS0_IRQn`, IRQ 3 (`nrf52840.h` line 88) |
| `NRF_TWIS1` | 0x40004000 | `NRF_TWIM1`, `NRF_SPIM1`, `NRF_SPIS1` | `SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQn`, IRQ 4 (line 89) |

The base addresses are `nrf52840.h` lines 3003 and 3009. An instance runs one of its peripherals at a time: a slave on `NRF_TWIS0` and a master on `NRF_TWIM0` cannot both be used. The board's handler for the line calls the handlers of the adapter in use.

## Pins

`SetParameters()` configures SCL and SDA as the master does: an input with the input buffer connected, the internal pull-up on, and the drive S0D1, the open-drain drive of the bus (`nrf52840_bitfields.h` line 8429). The pull-ups are the chip's own.

## Parameters

| Field | Value on this port |
|-------|--------------------|
| `mode` | `Slave` only. `Master` returns `notSupported` |
| `slaveAddress` | Seven bits (`ADDRESS[0]`, `nrf52840_bitfields.h` line 16476). Above 0x7F, `invalidParameter` |
| `speed` | Not used. The TWIS has no clock: the master sets the rate |
| `clockStretching` | Always on. `false` returns `notSupported` |
| `addressingMode` | `B7` only. `B10` returns `notSupported` |
| `dutyCycle`, the input filters | Not supported (`notSupported`) |

`SetParameters()` is refused with `busy` while the listen is on, or while a hold or a replay is pending (ruling 36). The caller calls `SetSlaveListen(false)` first. A refused call keeps the previous parameters, and a call that is accepted disables the TWIS and writes the new registers.

## Buffers

The TWIS needs two buffers, given before the listen starts:

```cpp
alignas(4) static std::array<uint8, 16> receive{};
alignas(4) static std::array<uint8, 16> transmit{};

slave.SetSlaveBuffers(receive, transmit);
```

`receive` takes the bytes the master writes, and `transmit` holds the bytes a master reads. Both must be in RAM, because EasyDMA reads and writes them, and at most 0xFFFF bytes (`nrf52840_bitfields.h` lines 16422 and 16452). `SetSlaveBuffers()` refuses a buffer outside RAM with `invalidParameter`. `SetSlaveListen(true)` returns `invalidParameter` while either buffer is empty.

**Lifetime.** EasyDMA reads and writes the two spans during a transfer, at any time after the listen starts. The caller keeps them alive and does not touch them from `SetSlaveListen(true)` until `SetSlaveListen(false)` or `Deinitialization()`. `SetSlaveBuffers()` while the listen is on returns `busy` and keeps the old spans.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Refused with `busy` while the listen is on, or a hold or a replay is pending. Otherwise it checks the options and the pins, then disables the TWIS, sets the pins and the address, and writes ORC. |
| `SetSlaveBuffers()` | The receive and transmit buffers, as above. Refused with `busy` while the listen is on, before the buffer checks. |
| `SetSlaveListen(true)` | Enables the TWIS and its interrupts. |
| `SetSlaveListen(false)` | Disables the TWIS. A held transfer ends with it: the bus is released. |
| `SupportsSlaveHold()` | `true`. |
| `HoldSlave()` | Valid inside `onSlaveAddressMatch`; `busy` elsewhere. |
| `ReleaseSlave()` | Takes the hold and replays the match from a thread; `ok` and no effect when nothing is held. |
| `IrqErrorHandler()`, `IrqEventHandler()` | The error and the events of the instance. The board's handler for the line calls them in this order, so an overflow is reported before the STOPPED that ends its transfer. |
| `Deinitialization()` | Ends the listen and disables the TWIS. The pins stay configured. |

The NVIC line is enabled by the board, as for the master.

## Callbacks and order

The callbacks are the base's (`I2cAdapter.md`), in this order:

- A write is `onSlaveAddressMatch(false)`, then `onSlaveRead(byte)` once per received byte, then `onSlaveStop(false)` and `onSlaveEndTransfer()`.
- A read is `onSlaveAddressMatch(true)`, then `onSlaveWrite()` once per byte of the transmit buffer, then `onSlaveStop(true)` and `onSlaveEndTransfer()`.
- A repeated START is the next `onSlaveAddressMatch`, with no stop before it.
- A probe (a write with no data) is `onSlaveAddressMatch(false)`, `onSlaveStop(false)` and `onSlaveEndTransfer()`.

The received bytes are delivered at the end of the transfer, not as they arrive. The EasyDMA stores them in the receive buffer while the master clocks them, so `onSlaveRead` runs after `RXD.AMOUNT` is known. The transmit buffer is filled before the read is prepared, so `onSlaveWrite` runs for every byte of it, whether or not the master reads them all.

## Hold

The TWIS stretches SCL after a write or a read event until the slave triggers `PREPARERX` or `PREPARETX`. The nRF52840 product specification (TWIS chapter, "TWI slave responding to a read command" and the write section) states this: the clock is stretched until the PREPARE task. A hold is therefore the missing PREPARE: `HoldSlave()` inside `onSlaveAddressMatch` leaves the task out, and `ReleaseSlave()` replays the match, so `onSlaveAddressMatch` runs a second time for it and that call serves the transfer. The hold uses no SUSPEND or RESUME task.

- A stop of the listen during a hold (`SetSlaveListen(false)`) disables the TWIS (`ENABLE` Disabled, `nrf_twis.h` line 810), which releases the bus. The nrfx TWIS driver uses the same disable when it uninitializes (`nrfx_twis.c` lines 88 to 93).
- An error during a hold ends the hold without a replay. The adapter triggers `TASKS_STOP` ("Stop TWI transaction", `nrf52840_bitfields.h` line 16108), and the STOPPED event that follows calls nothing: the error ended the transfer (ruling 35).
- A stop inside `onSlaveAddressMatch` arms nothing, and a `HoldSlave()` after it returns `notSupported`.
- **No callback runs after `SetSlaveListen(false)` returns** (ruling 34). A stop from a thread waits for a `ReleaseSlave()` replay that runs in another task to finish, and the check and the disable are one critical section, so the replay cannot start between them. The replay's owner is the task that calls `ReleaseSlave()`. A stop from the replay's own callback does not wait, since that callback is the owner's, and the replay ends when it returns; after such a stop nothing more is called (the sequence checks the listen before each call and prepares nothing).
- The owner comes from `I2cSlaveAdapterNRF52::SetCurrentTaskHook()`. The port has no task scheduler, so without a hook every call has the same owner and a stop never waits. A port with a scheduler sets the hook to its current task handle. An interrupt never waits.

## Errors

- `OVERFLOW` (`ERRORSRC` bit 0, "RX buffer overflow detected, and prevented"): a byte past `receive` is NACKed and dropped, and it is reported through `onError(Error::OverUnderRun)`. The error ends the write (ruling 35): the bytes the buffer holds are not delivered, and no `onSlaveStop` or `onSlaveEndTransfer` follows.
- `OVERREAD` (bit 3, "TX buffer over-read detected, and prevented"): a master that reads past `transmit` gets the ORC byte, which is 0xFF here. This is the normal end of a long read, and it is not reported.
- `DNACK` (bit 2, "NACK sent after receiving a data byte"): cleared with the other flags. The overflow that causes it is the error that is reported.

The flags are cleared by writing the value back, as nrfx does (`nrf_twis.h` lines 792 to 795, `nrf_twis_error_source_get_and_clear`).

## Not supported

- Master operations: `WriteArray`, `ReadArray` and their asynchronous forms, `CheckDevice` and `Scan` return `notSupported`.
- 10-bit addressing, the 16/9 duty cycle, the input filters, clock stretching off, and the speed.

## Self-test

The board check of the slave is the lead's: an ESP32 master reads and writes the slave on the jumpered pins. The demo `NRF52840I2cSlave` (`.demo/NRF52840`, `Application/DemoI2cSlave`) serves a small `I2cRegisterView` map on P0.17 (SCL) and P0.20 (SDA), at address 0x50.
