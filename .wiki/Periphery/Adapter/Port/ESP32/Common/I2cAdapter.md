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

The probe is invisible on this port, so a master that only probes a slave does not reach the application.

## Read

`on_request` runs in the interrupt. The adapter calls AddressMatch(true), then:

1. resets the TX FIFO (`i2c_ll_txfifo_rst`), so bytes a previous master left unread are not sent again;
2. calls Write() `SOC_I2C_FIFO_LEN` times (32 on the ESP32-C6) and writes them to the FIFO;
3. enables the TX interrupt and clears the stretch.

The order is the one `i2c_slave_write` uses (`i2c_slave_v2.c`, lines 380-418). The adapter does not call `i2c_slave_write`: it takes a mutex with a wait (line 368), which an interrupt cannot do.

Write() runs 32 times at every read match, however many bytes the master reads.

A read longer than 32 bytes: when the FIFO empties, the driver's TX_EMPTY handler finds its ring empty, writes nothing, and disables the TX interrupt (`i2c_slave_v2.c`, lines 74-87), and then clears the stretch (lines 139-141). The source does not say which byte the hardware then sends from an empty FIFO. This must be measured on a board before a long read is relied on.

The end of a read is not reported by the driver on this chip: its COMPLETE handler calls `on_request` only without the stretch cause (lines 183-190). The adapter reports Stop(true) and EndTransfer at the next event (a write or a read) or at `StopSlaveListen`.

## Hold

| Call | Effect |
|------|--------|
| `HoldSlave()` in onSlaveAddressMatch | Holds the transfer. Outside the callback it returns `busy`. |
| `ReleaseSlave()` | Replays the held transfer. onSlaveAddressMatch runs again for the same match; that call serves it or holds again. |

A held read is not filled. Its stretch stays on, so SCL stays low and the master waits. `ReleaseSlave` then fills the FIFO and clears the stretch.

A write cannot be held on the bus, because the receive FIFO drains at once (`i2c_slave_v2.c`, lines 142-145). The adapter copies the held bytes into a buffer of 64 bytes (`deferredCapacity`) and delivers them in `ReleaseSlave`:

- A second write that arrives while one is deferred is dropped, and onError(OverUnderRun) is reported. The deferred write is still delivered.
- A held write longer than 64 bytes ends with onError(OverUnderRun), then Stop(false) and EndTransfer, with no bytes.
- A write that arrives while `ReleaseSlave` replays is dropped with onError(OverUnderRun).
- A read that follows a deferred write, even a fresh one, waits behind it: the write is delivered first.

## Stop

`StopSlaveListen` discards a deferred write and releases a held read: the TX FIFO is reset and the stretch cleared, so the master reads an empty FIFO. It reports a pending read end first, then deletes the driver device.

A stop from inside a callback does not delete the device, because the driver's interrupt must not delete it. The next call from a thread (`StopSlaveListen`, `SetParameters` or `Deinitialization`) deletes it. Until then the device ignores events and answers reads with an empty FIFO.

If onSlaveWrite stops the listen during a read's fill, the fill is dropped, the FIFO is left empty and the stretch released.

## Buffers

The driver's receive ring and buffer are 256 bytes. A write longer than that loses its tail, because the driver drops a byte that does not fit the ring without a report (`i2c_slave_v2.c`, lines 102-105). The send ring is one FIFO length: the adapter fills the FIFO itself and never writes the ring.

## Thread safety

State the interrupt shares with the thread is `volatile`. `ReleaseSlave` takes the hold in one `System::CriticalSection`, and runs the replay after the section closes.
