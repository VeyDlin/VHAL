# I2cRegisterRemote

Header: `#include <Protocols/I2cRegister/I2cRegisterRemote.h>`

The master side of a described map over I2C. A remote reads and writes the values of a [RegisterMap](../../Utilities/Data/RegisterMap/RegisterMap)
by id, through an I2C bus, by the I2C placement each value has in the description (`.I2c(address)`). It is the I2C counterpart of
[ModbusRemote](../Modbus/ModbusView#client-side): the same free `Read` and `Write`, and the same compile-time checks.

```cpp
using Bus = I2cRegisterBus<I2cAdapterG4>;

Bus bus(port);
I2cRegisterRemote<Registers, Bus> remote(bus, 0x2A);
Result<uint16> level = Read<Register::level>(remote);
ResultStatus status = Write<Register::level>(remote, 300);
```

The map is a description or the shared form of a binding; both give the same placements. The remote's type names its map, so the
free functions need no map argument.

| Parameter | Default | Meaning |
|---|---|---|
| `Map` | (none) | A described map: a `RegisterMapDescription`, or a `RegisterMap` or `RegisterMapBinding`. |
| `Bus` | (none) | An `I2cRegisterBus<Adapter>`. The remote keeps a reference, so the bus must outlive it. |
| `Order` | `ByteOrder::big` | The byte order of a multi-byte value on the wire. It must match the view's order. |
| `AddressWidth` | `1` | The register pointer's size in bytes: 1 or 2, high byte first. It must match the view's `AddressWidth`. |

Each `Read` and `Write` is one transaction of the value's bytes: a read is the pointer, a repeated START and the read; a write is the
pointer and the data. The device address is the one given to the constructor.

## Compile-time checks

- A value without an I2C placement does not compile: `RegisterMap: the value has no I2C placement`.
- A write-only value does not compile to `Read`: `RegisterMap: a write-only value cannot be read over I2C`.
- A read-only value does not compile to `Write`: `RegisterMap: a read-only value cannot be written over I2C`.
- `AddressWidth` is 1 or 2.

## Writes are fire-and-forget

I2C has no reply to a write. `Write` returns `ok` once the bytes are on the bus, even when the slave refuses the value: a value out of
its range, or a batch the map refuses. The slave's view counts the refusal in `RejectedBatches()`, but the master cannot read that
count. A master that needs the value to be what it wrote reads it back with `Read`.

When the bus reports a status other than `ok`, such as `nack` for a device that does not answer its address, `Read` and `Write` return
that status unchanged.
