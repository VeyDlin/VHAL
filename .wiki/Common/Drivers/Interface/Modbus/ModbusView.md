# ModbusView

Header: `#include <Drivers/Interface/Modbus/ModbusView.h>`

The Modbus projection of a bound map. A `ModbusView` serves each request by register address, over the big-endian byte stream of
the registers: register `r` of a request is bytes `2r` and `2r+1` of the stream, so an entry of `N` registers at address `a`
occupies the stream from byte `2a` to `2a+2N-1`, most significant byte first. A `ModbusServer` takes a view as its third argument.

The view takes a bound map: a `RegisterMap` (device form) or a `RegisterMapBinding` (shared form). A view of a description alone
is a compile error (see [RegisterMap](../../../Utilities/Data/RegisterMap/RegisterMap)).

```cpp
using View = ModbusView<MotorMap>;

std::array<uint8, 2> bytes{};
ResultStatus status = View::ReadBytes(RegisterTable::Holding, 0x0010, 2, bytes);   // the setpoint, big-endian
```

`RegisterView` is `ModbusView` of a `RegisterMap` built with the Modbus builder; the two are the same template.

## Address API

| Method | Table | What it does |
|---|---|---|
| `ReadBytes(table, address, byteCount, out)` | any | Reads an even count of bytes of the stream |
| `WriteBytes(table, address, bytes)` | holding only | Writes an even count of bytes; the whole request is checked first |
| `ReadWords(table, address, out)` | holding, input | Reads up to 125 registers |
| `WriteWords(table, address, values)` | holding only | Writes up to 123 registers (the FC 10 limit); a longer request is `invalidParameter` |
| `ReadBits(table, address, out)` | coil, discrete | Reads one `bool` per coil |
| `WriteBits(table, address, values)` | coil only | Writes one `bool` per coil |
| `ReadPackedBits(table, address, quantity, out)` | coil, discrete | Packs the coils, least significant bit first |
| `WritePackedBits(table, address, quantity, packed)` | coil only | Writes the coils from packed bits |

Each request is checked before anything is written. A register with no entry gives `badAddress`. A scalar entry must lie inside a
write, so a write of part of a scalar is `badAddress`; an array entry may be written in part. An entry that a request covers is read
once per pass: a read takes one pass, and a write of a part of an array reads the entry in its check pass and again in its write pass.
A value is read or written by its source. The elements of an array that a write does not cover are stored from their live value and are
not checked, as the RegisterMap page states.

```cpp
std::array<bool, 16> coils{};
ResultStatus read = View::ReadBits(RegisterTable::Coil, 0x0000, coils);

std::array<uint8, 2> packed{ 0xA5, 0x3C };
ResultStatus written = View::WritePackedBits(RegisterTable::Coil, 0x0000, 16, packed);
```

## Client side

A client reads and writes the same values by id, over its protocol. `ModbusRemote` takes a description (or a binding) and a
`ModbusClient`, and finds each value's Modbus placement at compile time. The free `Read` and `Write` take the remote; the remote's
type names its description, so no map argument is needed.

```cpp
using Plc = ModbusClient<Link, RtuFramer, +[] {
	return ClientBuilder().SlaveAddress(1).Timeout(500).Retries(2);
}>;

Plc plc(link);
ModbusRemote<MotorDescription, Plc> remote(plc);
Result<uint16> setpoint = Read<Value::setpoint>(remote);
ResultStatus status = Write<Value::setpoint>(remote, 300);
```

A value without a Modbus placement does not compile. A write to an input or a discrete table does not compile. The remote stores
no source; it holds the client reference only.

## Errors

The server maps the view's status to an exception: `badAddress` and `accessError` give exception 02, `invalidData` gives 03, and
`error` gives 04. A request refused by a check (02 or 03) writes nothing. A set function that fails (04) stops the write pass, and the
entries stored before it stay written.
