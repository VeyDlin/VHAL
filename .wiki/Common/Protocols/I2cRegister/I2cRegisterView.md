# I2cRegisterView

Header: `#include <Protocols/I2cRegister/I2cRegisterView.h>`

The register view of a bound map, served through an I2C slave. The values are placed on the I2C map with `.I2c(address)` in the map's
description (see [RegisterMap](../../Utilities/Data/RegisterMap/RegisterMap)). A value's first byte is at its address, and each further
byte takes the next address up.

```cpp
I2cRegisterView<Registers, I2cAdapterG4> view(port);
view.onCommitted = &OnRegistersWritten;   // or view.SetOnCommitted(...) for a hook set while the bus runs
view.Start();                             // the adapter's callbacks are set and the slave listen is on
```

| Member | What it does |
|---|---|
| `Start()` | Sets the adapter's slave callbacks and turns the listen on. In thread mode it returns `notSupported` when the adapter cannot hold the bus. |
| `Stop()` | Turns the listen off. |
| `Process()` | Thread mode: commits a ready write, then releases a held address match. Interrupt mode: does nothing. |
| `SetOnCommitted(hook)` | Sets the hook that runs after a commit, with the ids of the values written. |
| `DroppedWrites()` | The writes dropped (see below). |
| `RejectedBatches()` | The batches the map refused. |
| `LastStatus()` | The status of the last commit, or of the last failed read. |

## Template parameters

| Parameter | Default | Meaning |
|---|---|---|
| `Bound` | (none) | A bound map: `RegisterMap` or `RegisterMapBinding`. |
| `Adapter` | (none) | The I2C adapter. It needs the slave contract. |
| `Order` | `ByteOrder::big` | The byte order of a multi-byte value on the wire. |
| `AddressWidth` | `1` | The register pointer's size in bytes: 1 or 2, high byte first. |
| `MaxTransaction` | `32` | The most data bytes of one write, and of one read. |
| `CommitInInterrupt` | `false` | `true` commits a write in the STOP or the repeated START, inside the interrupt. |

## The wire format

A write is the pointer bytes, then the data. A read starts at the pointer.

- A write with only the pointer sets the pointer. It commits nothing and counts nothing.
- A write with data is committed as one batch: the data is cut into the values it covers, from the pointer upward, and written with
  the map's `WriteBatch`. A batch that fails its checks writes nothing: `WriteBatch` checks every record before it stores one, so a
  value out of its range leaves all of them unchanged. A set function that fails during the stores stops the batch, and the records
  before it stay written, as `WriteBatch` documents (`Utilities/Data/RegisterMap/RegisterMapBinding.h`). The view does not undo them.
- A write is dropped whole, and counts in `DroppedWrites`, when the data does not cover whole values, starts inside a value, reaches
  an address with no value, or is longer than `MaxTransaction`. A write with less than a full pointer is also dropped, and leaves the
  pointer alone.
- A read fills its send buffer at the address match, from the pointer upward, one batch read per value. A byte with no value is `0xFF`,
  and so is a byte past `MaxTransaction`. The pointer does not move after a read.
- The pointer is set by the most recent write that has a full pointer.

## Thread mode and interrupt mode

In thread mode (the default) the interrupt only stores a write. The write is committed by `Process()`, in a thread. While a write waits
for its commit, an address match is held, so the master waits on the bus until the commit is done. A write of the pointer alone never
waits, so a write followed by a read of the pointer needs no hold. `Start()` needs an adapter that can hold the bus: `SupportsSlaveHold()`
must be true, or `Start()` returns `notSupported`.

If the adapter refuses a hold while a write waits (`HoldSlave()` is not ok), `LastStatus` records the refusal and the waiting write is
kept for `Process()`. A read in that match is served from the map as it stands. A write in that match is dropped at its STOP, and
counts in `DroppedWrites`; its bytes are not stored.

In interrupt mode the write is committed at the STOP, or at the repeated START, inside the interrupt. No hold is used, and `Process()`
does nothing. Use it on an adapter that cannot hold the bus, and keep the commit short: a write runs the map's checks and its set functions
in the interrupt.

## Compile-time checks

- `AddressWidth` is 1 or 2.
- With a one-byte pointer, every placement and the end of every value must stay at or below `0xFF`.
- Two values with an I2C placement may not share a byte.
- A value with an I2C placement cannot have a fallible source: its read runs in the interrupt.

The checks are `static_assert`s over the entries of `Bound`, each with its own message. A map that breaks one fails to compile with that
message.

## Limits

The buffers are static: `AddressWidth + MaxTransaction` bytes for a write and `MaxTransaction` bytes for a read. A read fills its buffer
in the interrupt at the address match, which is why a fallible source is refused.

The commit keeps its records and ids on the stack: `recordCapacity` `ByteRecord`s (`sizeof(ByteRecord)` each) and `recordCapacity`
16-bit ids. `recordCapacity` is the number of values with an I2C placement, capped by `MaxTransaction`, since a commit makes at most one
record per placed value. In interrupt mode the commit runs on the interrupt stack, so that size counts against the interrupt's stack.

The counters and `LastStatus` are `volatile`: the interrupt writes them and the thread reads them. A 32-bit access is one access on the
targets, so a reader sees a whole value.
