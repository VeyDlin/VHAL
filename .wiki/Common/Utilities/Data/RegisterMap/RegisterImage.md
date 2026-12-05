# RegisterImage

Header: `#include <Utilities/Data/RegisterMap/RegisterImage.h>`

A RAM copy of a register set, with a typed face over one byte array. Each register's value sits at a constant offset, the widest
values first, so the storage has no padding. `Load`, `Store` and `Verify` are templates over the
[`RegisterBus`](RegisterBus) concept; a driver that uses only `Get` and `Set` instantiates none of them and links no register table.

```cpp
#include <Utilities/Data/RegisterMap/BitField.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>

constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();
constexpr auto GyroDlpf = BitField<3>(Config, 0);

using Image = RegisterImage<Config>;
Image image{};

ResultStatus ok = image.Set<GyroDlpf>(3);       // the other bits of Config stay 0
ResultStatus bad = image.Set<GyroDlpf>(8);      // outOfRange: the image does not change
uint8 raw = image.Get<Config>();
ResultStatus whole = image.Set<Config>(0x05);
```

The image is zero-initialised. A field set changes only that field's bits, so every bit the sequence does not set stays zero until
`Load` fills the register with the device's value. `Set` marks the register dirty; `Load` marks it loaded.

## Load, Store, Verify

```cpp
Bus bus;
RegisterFailure loaded = image.Load(bus);       // bursts in address order
RegisterFailure stored = image.Store(bus);      // the dirty registers, bursts in address order
RegisterFailure verified = image.Verify(bus);   // reads back the loaded registers under the read-back mask
```

- `Load` reads the readable, non-read-to-clear registers in bursts. A run is a set of registers whose byte addresses are contiguous
  on one device and table; a read-to-clear register is skipped and breaks the run.
- `Store` writes the dirty registers in address order. Adjacent dirty registers are one burst; a clean register or an address gap
  breaks the run. A failure keeps every dirty bit, so a retry writes the registers again; a success clears them.
- `Verify` reads the same runs as `Load` and compares every loaded register under its read-back mask (all ones for the register's
  width). A mismatch is `writeError` with the register's declaration index. A register that was not loaded yet is skipped.
- A failure reports the declaration index of the first register of the failing run.

The RAM cost is the value bytes plus one loaded bit and one dirty bit per register: an 8-bit register costs 1.25 bytes, a 16-bit
register 2.25 bytes.

## The view

The script's interpreter sees the image through a type-erased `RegisterImageView`, so it is not templated on the image:

```cpp
std::array<uint8, 8> scratch{};
RegisterImageView view = image.View(scratch);
uint8 slot[2] = {};
uint8 width = view.readSlot(view.context, 0, slot);    // the value in wire order, or 0 for a bad slot
uint8 run[1] = { 0x01 };
ResultStatus stored = view.writeRun(view.context, 0, run);
```

`readSlot` takes the register's declaration index and returns its width. `writeRun` takes a run's index and exactly the run's bytes.
`buffer` is the caller's span for a `BurstRead` that targets a caller span rather than an image run.

## Compile-time rules

| Rule | Message |
|---|---|
| A `Set` on a read-only register or field | `RegisterImage: a read-only register cannot be set` |
| Two registers at one table, device and address | `two registers share a table, device and address` |
| More than 255 registers or runs | `RegisterImage: the script slot and run indices are one byte, so 255 registers is the limit` |
