# I2cRegisterRemote

Header: `#include <Protocols/I2cRegister/I2cRegisterRemote.h>`

The master side of a described map over I2C. A remote reads and writes the values of a [RegisterMap](../../Utilities/Data/RegisterMap/RegisterMap)
by id, through an I2C bus, by the I2C placement each value has in the description (`.I2c(address)`). It is the I2C counterpart of
[ModbusRemote](../Modbus/ModbusView#client-side): the same free `Read` and `Write`, and the same compile-time checks.

The example uses a stand-in port with the bus's master contract: a board's `I2cAdapterG4` has `ReadArray` and `WriteArray`, and takes its place.

```cpp
#include <Drivers/Bus/RegisterBus/I2cRegisterBus.h>
#include <Protocols/I2cRegister/I2cRegisterRemote.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>

// The port's I2C master contract, as a stand-in: the bus calls ReadArray and WriteArray. A board's I2cAdapterG4 has both.
struct Port {
	template<typename Address>
	ResultStatus ReadArray(uint8, Address, uint8*, uint32) {
		return ResultStatus::ok;
	}


	template<typename Address>
	ResultStatus WriteArray(uint8, Address, const uint8*, uint32) {
		return ResultStatus::ok;
	}
};


enum class Register : uint16 {
	setpoint = 0x0000,
	level = 0x0002
};


uint8 setpoint = 0;
uint16 level = 0;


bool CheckSetpoint(uint8 value) {
	return value <= 100;
}


using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::setpoint>(Variable(&setpoint, &CheckSetpoint)).I2c(0x00)
		.Entry<Register::level>(Variable(&level)).ReadOnly().I2c(0x02);
}>;


using Bus = I2cRegisterBus<Port>;


Port port;
Bus bus(port);
I2cRegisterRemote<Registers, Bus> remote(bus, 0x2A);


// The write is ok once the bytes are sent. The read is one transaction of the value's bytes.
bool SetAndReadBack() {
	if (Write<Register::setpoint>(remote, 30) != ResultStatus::ok) {
		return false;
	}
	Result<uint16> levelNow = Read<Register::level>(remote);
	return levelNow.IsOk();
}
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
pointer and the data. The device address is the one given to the constructor. A write sends the pointer, then the value's bytes in the
map's `Order`, so the view reads the same bytes back as the value.

## Compile-time checks

- A value without an I2C placement does not compile: `RegisterMap: the value has no I2C placement`.
- A write-only value does not compile to `Read`: `RegisterMap: a write-only value cannot be read over I2C`.
- A read-only value does not compile to `Write`: `RegisterMap: a read-only value cannot be written over I2C`.
- `AddressWidth` is 1 or 2.
- With a one-byte pointer, a value's last byte must stay at or below `0xFF`. A placement above it does not compile, with the view's
  message `I2cRegisterView: with a one-byte address every placement and value end must stay at or below 0xFF`.

## Writes are fire-and-forget

I2C has no reply to a write. `Write` returns `ok` once the bytes are on the bus, even when the slave refuses the value: a value out of
its range, or a batch the map refuses. The slave's view counts the refusal in `RejectedBatches()`, but the master cannot read that
count. A master that needs the value to be what it wrote reads it back with `Read`.

When the bus reports a status other than `ok`, such as `nack` for a device that does not answer its address, `Read` and `Write` return
that status unchanged.
