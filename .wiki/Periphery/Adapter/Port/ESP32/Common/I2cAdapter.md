# I2cAdapter (ESP32)

The [I2C adapter](../../../I2cAdapter.md) on the ESP32 I2C controller, class `I2cAdapterESP`, alias `AI2c`. This page covers slave mode. The master operations are the ESP-IDF master driver's and are not described here.

Header: `#include <Adapter/Port/ESP32/Common/I2cAdapterESP.h>`

## Availability

Slave mode needs `CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2` and `SOC_I2C_SLAVE_CAN_GET_STRETCH_CAUSE`. Without either, `SetParameters` with `mode` `Slave` returns `notSupported`. The classic ESP32 and the ESP32-C2 have no stretch cause, so they have no slave mode.

The version 2 driver stretches SCL on each read address match until the adapter clears it, and calls `on_request` at that match (`components/esp_driver_i2c/i2c_slave_v2.c`, lines 118-137).

## Bus events

| Bus transfer | Callbacks |
|--------------|-----------|
| A write | AddressMatch(false), Read(byte) per byte, Stop(false), EndTransfer |
| A read | AddressMatch(true), Write() 32 times, and then Stop(true) and EndTransfer at the next event |
| A write followed by a read in one interrupt (repeated START) | The write with no Stop, then the read |
| A probe (an address with no data) | Nothing. The driver reports no callback without bytes (`i2c_slave_v2.c`, lines 122 and 171) |

The probe is invisible on this port, so a master that only probes a slave does not reach the application. This is unverified on hardware: the claim comes from the driver source, and no board has measured it yet.

The driver calls `on_request` for every address match, a write too (`i2c_slave_v2.c`, lines 134-137, with no direction check). The adapter reads the read/write status first: a write match only clears the stretch, with no callback and no fill.

## Read

`on_request` runs in the interrupt. The adapter calls AddressMatch(true), then:

1. resets the TX FIFO (`i2c_ll_txfifo_rst`), so bytes a previous master left unread are not sent again;
2. calls Write() `SOC_I2C_FIFO_LEN` times (32 on the ESP32-C6) and writes them to the FIFO;
3. enables the TX interrupt and clears the stretch.

The order is the one `i2c_slave_write` uses (`i2c_slave_v2.c`, lines 380-418). The adapter does not call `i2c_slave_write`: it takes a mutex with a wait (line 368), which an interrupt cannot do.

Write() runs 32 times at every read match, however many bytes the master reads, unless a stop inside one of the calls ends the fill (see Stop).

A read longer than 32 bytes: when the FIFO empties, the driver's TX_EMPTY handler finds its ring empty, writes nothing, and disables the TX interrupt (`i2c_slave_v2.c`, lines 74-87), and then clears the stretch (lines 139-141). The source does not say which byte the hardware then sends from an empty FIFO. This must be measured on a board before a long read is relied on. What the master reads past the bytes in the FIFO is not verified on hardware: the spec's 0xFF for this case is not confirmed on ESP32, and a board check is pending.

The end of a read is not reported by the driver on this chip: its COMPLETE handler calls `on_request` only without the stretch cause (lines 183-190). The adapter reports Stop(true) and EndTransfer at the next event (a write or a read) or at `StopSlaveListen`.

## Hold

| Call | Effect |
|------|--------|
| `HoldSlave()` in onSlaveAddressMatch | Holds the transfer. Outside the callback it returns `busy`. |
| `ReleaseSlave()` | Replays the held transfer. onSlaveAddressMatch runs again for the same match; that call serves it or holds again. |

A held read is not filled. Its stretch stays on, so SCL stays low and the master waits. `ReleaseSlave` then fills the FIFO and clears the stretch.

A write cannot be held on the bus, because the receive FIFO drains at once (`i2c_slave_v2.c`, lines 142-145). The adapter copies the held bytes into a buffer of 64 bytes (`deferredCapacity`) and delivers them in `ReleaseSlave`:

- A second write that arrives while one is deferred is dropped, and onError(OverUnderRun) is reported. The deferred write is still delivered.
- A held write longer than 64 bytes ends with onError(OverUnderRun), and no Stop or EndTransfer follows, whether or not a STOP or a repeated START comes after it (ruling 35). A repeated START read after it is reported as its own match, with no Stop between.
- A write that arrives while `ReleaseSlave` replays is dropped with onError(OverUnderRun).
- A delivered write ends with Stop(false) and EndTransfer. The one exception is a delivered write that a repeated START follows, which gets no Stop (see Bus events). A write that a stop discards, or that is oversize, ends with no Stop and no EndTransfer (rulings 34 and 35).
- A read that follows a deferred write, even a fresh one, waits behind it: the write is delivered first.

## Stop

`StopSlaveListen` discards a deferred write with no Stop and no EndTransfer (ruling 34), and releases a held read: the TX FIFO is reset and the stretch cleared, so the master reads an empty FIFO. It reports a pending read end before it returns, once, then deletes the driver device. From a thread it first waits for an event in progress and for a replay that another task runs; from the replay's own task it does not wait (see Thread safety).

`SetParameters` returns `busy` while the listen is on, or while a held read or write or a replay is pending (ruling 36). The caller stops the listen first.

A stop from inside a callback does not delete the device, because the driver's interrupt must not delete it. The next call from a thread (`StopSlaveListen`, `SetParameters` or `Deinitialization`) deletes it. Until then the device ignores events and answers reads with an empty FIFO.

If onSlaveWrite stops the listen during a read's fill, the listen is checked after each call, so no further onSlaveWrite runs. The fill ends there, the FIFO is left empty and the stretch released.

A read request that arrives while `ReleaseSlave` replays a held read is served by that replay, once: the stretch that is still up is the held read's, so it gets one fill and one clear.

## Buffers

The driver's receive ring and buffer are 256 bytes. A write longer than that loses its tail, because the driver drops a byte that does not fit the ring without a report (`i2c_slave_v2.c`, lines 102-105). The send ring is one FIFO length: the adapter fills the FIFO itself and never writes the ring.

## Thread safety

The interrupt and the thread share state under one `System::CriticalSection`. On this port it is the port's spinlock (`portENTER_CRITICAL_SAFE`, RISC-V `portmacro.h`), which an interrupt may take, so the same lock guards both sides.

Each side decides under the lock and acts outside it: no callback and no FIFO fill runs inside the lock. Two claims keep the sides apart. The interrupt claims its event (`interruptInEvent`), and `ReleaseSlave` claims its replay (`threadReplaying`). A claim is taken only when the other side holds none.

- `ReleaseSlave` waits for an event in progress. It returns busy when called from an interrupt callback, since it would wait for its own event.
- `StopSlaveListen` from a thread waits for an event in progress, and for a replay that another task owns (`replayOwner`). Under the lock it checks both. If either is there, it releases the lock, sleeps 1 ms with `System::DelayMs(1)` (not a yield: a yield runs only ready tasks of equal or higher priority, so a lower-priority replay owner would never run), and checks again. When neither is there, it clears the listen and takes the decision (the pending read end, the released stretch, the device teardown) in the same critical section, so no event or replay can start between the check and the decision (ruling 34). From inside a callback, or from the replay's own task, it does not wait, and the device is kept (see Stop).
- `ReleaseSlave` starts a replay only while the listen is on, checked under the lock. A stop that has ended the listen leaves nothing to replay.
- `deferredBytes` and `deferredLength` are handed off by `writeDeferred`, not locked on every access (see the comment on the shared state in I2cAdapterESP.h).
- The replay's FIFO writes run outside the driver's spinlock. This is safe: the stretch keeps the bus idle, so no transfer is in the FIFO; the TX ring is empty, so `i2c_slave_handle_tx_fifo` only disables the TX interrupt (`i2c_slave_v2.c`, lines 83-85); and the stretch is cleared last.
