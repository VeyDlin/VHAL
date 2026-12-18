# RegisterMap

Header: `#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>`

A register map is the set of values a device serves: each value has an id, a type, an access mode and, optionally, a Modbus
placement (a table and an address) and an I2C placement (an address). The map owns no storage; each value reads and writes a user
variable or a pair of functions.

Two forms describe the same map:

- **Device form.** The sources are declared inline with the entries. Use it when one device serves its values and nothing else
  needs the description.
- **Shared form.** A `RegisterMapDescription` holds the ids, types, access and placements, with no sources. A `RegisterMapBinding`
  gives the sources. A client (a remote, a PC tool) takes the description alone, so it needs no source.

Both forms give the same results. Every mistake the compiler can see is a compile error with a message.

## Device form

```cpp
enum class Value : uint16 {
	setpoint = 0x0010,
	temperature = 0x0011,
	state = 0x0012
};

uint16 setpoint = 0;

bool CheckSetpoint(uint16 value) {
	return value <= 1000;
}

int16 ReadTemperature() {
	return -2;
}

uint8 ReadState() {
	return 7;
}

using Motor = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint>(Variable(&setpoint, &CheckSetpoint)).Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature>(Computed(&ReadTemperature)).Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::state>(Computed(&ReadState));
}>;

static_assert(BoundRegisterMap<Motor>);
static_assert(Motor::count == 3);
```

The type of an entry is the type of its source (`Motor::TypeOf<Value::setpoint>` is `uint16`). The access is the source's: a
`Variable` is writable, a `Computed` with no setter is read-only. `.WriteOnly()` after an entry makes its access Write: a master may
write the value and never read it. A source with no set function cannot take it, so `WriteOnly()` on such an entry is a compile error.

## Shared form

```cpp
using MotorDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::state, uint8>().ReadOnly();
}>;

using MotorMap = RegisterMapBinding<MotorDescription, +[] {
	return BindingBuilder()
		.Source<Value::setpoint>(Variable(&setpoint, &CheckSetpoint))
		.Source<Value::temperature>(Computed(&ReadTemperature))
		.Source<Value::state>(Computed(&ReadState));
}>;

static_assert(DescribedRegisterMap<MotorDescription>);
static_assert(!BoundRegisterMap<MotorDescription>);
```

The binding needs a source for every value of the description: a missing source, an extra source, a second source for one id, and a
source of another type are compile errors.

## I2C placement

`.I2c(address)` is a builder step that places a value on an I2C slave. The value's first byte is at the address given, and its bytes
take the addresses above it, one each, so a value that runs past 0xFFFF is a compile error. Any value type the map accepts can take it,
and a step can sit beside `.Modbus(...)` on the same entry:

```cpp
using Sensor = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().I2c(0x0010)
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011).I2c(0x0012)
		.Entry<Value::state, uint8>().ReadOnly();
}>;

static_assert(Sensor::Find<Value::setpoint>().i2c.hasI2c);
static_assert(Sensor::Find<Value::setpoint>().i2c.address == 0x0010);
static_assert(!Sensor::Find<Value::state>().i2c.hasI2c);
```

An entry without `.I2c` has none: `i2c.hasI2c` is false, and the entry takes no bytes for it. A repeated `.I2c` replaces the earlier
placement, as `.Modbus` does. As with `.Modbus`, a shared binding's source takes no I2C placement; the description gives it.

## Typed access

```cpp
uint16 now = Motor::Get<Value::setpoint>();
ResultStatus status = Motor::Set<Value::setpoint>(300);
```

`Set` checks the source for a set function, then the range, then the check function, then the set function. An unknown id is a
compile error.

**Access rule.** `Get` and `Set` are not restricted by the access mode. The access mode governs the protocol placements: a Modbus
master may not read a write-only value or write a read-only one. Firmware is not governed by it, and must read a value a master
wrote, such as a write-only key. `Set` returns `accessError` only when the value has no writable source.

## Fallible sources

A `Variable` or a `Computed` read cannot fail: a read that fails (a bus error, for one) has to return some value. A `Fallible` source
has a getter that returns a `Result<T>`, so the failure reaches the caller as a status:

```cpp
Result<uint16> ReadSensor() {
	if (!bus.Read(sensorAddress, value)) {
		return ResultStatus::busError;
	}
	return value;
}

using Sensor = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::sensor>(Fallible(&ReadSensor)).Modbus(RegisterTable::Input, 0x0030);
}>;

Result<uint16> read = Sensor::TryGet<Value::sensor>();   // read.IsErr() and read.Error() == busError when the bus read fails
```

`Fallible(&get)` is read-only; `Fallible(&get, &set)` and `Fallible(&get, &set, &check)` take a write, as `Computed` does. The failure path:

- `TryGet<Id>()` returns the `Result`: the getter's error, or ok with the value. `Get<Id>()` is the read of a value that cannot fail,
  so on a fallible value it is a compile error.
- `ReadBytes` and the Modbus view return the getter's status. A Modbus request that reads a failed value gets an exception reply: a bus
  error gets exception 04 (ServerFailure), since `ExceptionOf` in `ModbusServer.h` maps every status but badAddress, accessError and
  invalidData to 04. The registers of the request are not sent, so a multi-register read never carries a stale value.
- A partial write of a fallible array reads its current value in the check pass. A failed read returns its status and calls no set. A
  failed live read in the write pass fails that pass with `error`, as a failing set does.

`Atomic()` on a fallible value is a compile error. An Atomic() value is copied in a critical section, and a bus read must not run with
interrupts off. Maps without a fallible source compile to the same code as before this source existed.

## Run-time access by id

A protocol reads and writes by id at run time. These take a byte order and an id, and a byte offset into the value.

```cpp
std::array<uint8, 2> out{};
ResultStatus read = Motor::ReadBytes<ByteOrder::big>(0x0010, 0, out);   // out holds 0x00 0x00 when setpoint is 0

std::array<uint8, 2> newSetpoint{ 0x01, 0x2C };
std::array<ByteRecord, 1> batch{ ByteRecord{ 0x0010, 0, newSetpoint } };
ResultStatus written = Motor::WriteBatch<ByteOrder::big>(batch);       // 300, all or nothing for the batch

std::size_t index = Motor::IndexOf(0x0011);                             // the declaration index, or Motor::count
```

`WriteBatch` refuses two records for one id before any check (`invalidParameter`). A record is a whole value: a part of an array is
refused with `badAddress`, because a batch has no bound on its record count to keep the merged bytes of a part for. It checks every
record, once, then writes them. The checks run first: the plain records, then the Atomic() records in one critical section. The writes
follow in the same order, the Atomic() records in that section. A set function that fails in the write pass stops the pass; the records
before it stay written.

## Atomic and partial writes

`Atomic()` marks a value that a single CPU access cannot copy whole, such as a 64-bit counter an interrupt updates. The value is copied in a
critical section, so an interrupt cannot tear it. Each copy the map makes of an Atomic() value takes its own section: a `Get`, a `Set`, and a
read of its bytes.

A write of a request runs four passes. The checks of the plain entries run first, with no section. The checks of the Atomic() entries
follow in one critical section, then their stores in that same section. The stores of the plain entries run last, with no section. A
check that fails writes nothing, and no user function of a plain entry runs in a section. A map with no Atomic() entry runs the checks
and then the stores, with no section.

A check that relates several elements of one array needs `.Atomic()`. Without it, the stored value is the request merged with the live
elements that the check did not see.

A part of an array is merged with the value's current bytes. The check pass merges the request with a snapshot of the value and checks the
merge: each element against the range, then the check function. The write pass reads the live value again and stores the request's bytes
into it. A Variable array written in part runs that live read, merge and store in one short critical section. The elements the request
does not cover are stored from their live value and are not checked by the write, so a value that firmware changed between the two passes
is stored as it is.

## Concepts

- `DescribedRegisterMap<Map>`: a description or a binding. A remote takes this form.
- `BoundRegisterMap<Map>`: a binding, with the run-time access. `ModbusView` takes this form, so a view of a description is a compile
  error.

## Compile-time rules

| Rule | Message |
|---|---|
| A value type that is not an integer, bool or an array of them (float, struct, enum class) | `RegisterMap: a value type is an integer, bool, or an array of them` |
| Two entries with one id | `RegisterMap: two entries share one id` |
| A value with no source in a binding | `RegisterMap: a value has no source` |
| Two sources for one id | `RegisterMap: two sources are bound to one id` |
| A writable value whose source has no set function | `RegisterMap: a writable value needs a source with a set function` |
| An I2C placement whose value runs past address 0xFFFF | `RegisterMap: a value runs past I2C address 0xFFFF` |
| An I2C placement on a shared binding's source | `RegisterMap: a source takes no I2C placement; put the I2c step on the description` |
| A view of a description | `RegisterMap: the view needs a bound map` (the start of the message in `ModbusView`) |
| `Get` on a fallible value | `RegisterMap: a fallible value is read with TryGet, which reports a failed read` |
| An `Atomic()` value with a fallible source | `RegisterMap: an Atomic() value cannot have a fallible source: its read would run in a critical section` |

See [RegisterView](RegisterView) for the Modbus shorthand, and [ModbusView](../../../Protocols/Modbus/ModbusView) for the
address API that serves a map.
