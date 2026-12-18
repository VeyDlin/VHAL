# I2cRegisterView

Header: `#include <Protocols/I2cRegister/I2cRegisterView.h>`

The register view of a bound map, served through an I2C slave. The values are placed on the I2C map with `.I2c(address)` in the map's
description (see [RegisterMap](../../Utilities/Data/RegisterMap/RegisterMap)). A value's first byte is at its address, and each further
byte takes the next address up.

The examples use a stand-in port with the adapter's slave contract: a board's `I2cAdapterG4` has the same members, and takes its place.

```cpp
#include <Protocols/I2cRegister/I2cRegisterView.h>
#include <span>

// The port's I2C contract, as a stand-in. The view calls these members, and a board's I2cAdapterG4 has the same ones.
struct Port {
	enum class Error { None, OverUnderRun };


	template<typename Handler>
	void SetOnSlaveAddressMatch(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveRead(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveWrite(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveStop(const Handler&) {
	}


	template<typename Handler>
	void SetOnError(const Handler&) {
	}


	ResultStatus SetSlaveListen(bool) {
		return ResultStatus::ok;
	}


	bool SupportsSlaveHold() const {
		return true;
	}


	ResultStatus HoldSlave() {
		return ResultStatus::ok;
	}


	ResultStatus ReleaseSlave() {
		return ResultStatus::ok;
	}
};


enum class Register : uint16 {
	setpoint = 0x0000,
	level = 0x0002
};


uint8 setpoint = 0;
uint16 level = 0;
uint32 writesCommitted = 0;


bool CheckSetpoint(uint8 value) {
	return value <= 100;
}


using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::setpoint>(Variable(&setpoint, &CheckSetpoint)).I2c(0x00)
		.Entry<Register::level>(Variable(&level)).ReadOnly().I2c(0x02);
}>;


void OnRegistersWritten(std::span<const uint16> ids) {
	writesCommitted += static_cast<uint32>(ids.size());
}


Port port;
I2cRegisterView<Registers, Port> view(port);


// The hook runs after each commit. The view sets the adapter's callbacks in Start, and Start returns notSupported in thread mode when the
// port cannot hold the bus, so the caller checks the status.
bool StartRegisters() {
	view.onCommitted = &OnRegistersWritten;   // or view.SetOnCommitted(...) for a hook set while the bus runs
	if (view.Start() != ResultStatus::ok) {
		return false;
	}
	return true;
}
```

| Member | What it does |
|---|---|
| `Start()` | Sets the adapter's slave callbacks and its error callback, and turns the listen on. In thread mode it returns `notSupported` when the adapter cannot hold the bus. |
| `Stop()` | Turns the listen off. The callbacks stay set. |
| `Process()` | Thread mode: commits a ready write, then releases a held address match. Interrupt mode: does nothing. |
| `onCommitted` | The hook that runs after a commit, with the ids of the values written. `SetOnCommitted(hook)` sets it while the bus runs. |
| `onError` | The hook that runs when the adapter reports an error, after the view has dropped the write that the error ended. The view owns the adapter's error callback, so a handler set on the adapter is replaced by `Start()`; set this hook instead. |
| `DroppedWrites()` | The writes dropped (see below). |
| `RejectedBatches()` | The batches the map refused. |
| `LastStatus()` | The status of the last commit, or of the last failed read. |

## Interrupt form for a port that cannot hold the bus

A port that cannot hold the bus cannot serve in thread mode. Set `CommitInInterrupt` to `true`: the write is committed in the STOP or the
repeated START, and `Start()` does not need a hold.

```cpp
#include <Protocols/I2cRegister/I2cRegisterView.h>

// The port's I2C contract, as a stand-in. A port that cannot hold the bus reports it from SupportsSlaveHold, and the view still calls
// HoldSlave, so the members are the same as in thread mode.
struct Port {
	enum class Error { None, OverUnderRun };


	template<typename Handler>
	void SetOnSlaveAddressMatch(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveRead(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveWrite(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveStop(const Handler&) {
	}


	template<typename Handler>
	void SetOnError(const Handler&) {
	}


	ResultStatus SetSlaveListen(bool) {
		return ResultStatus::ok;
	}


	bool SupportsSlaveHold() const {
		return false;
	}


	ResultStatus HoldSlave() {
		return ResultStatus::notSupported;
	}


	ResultStatus ReleaseSlave() {
		return ResultStatus::notSupported;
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


Port port;
I2cRegisterView<Registers, Port, ByteOrder::big, 1, 32, true> view(port);


// No Process is needed: the write is committed inside the interrupt. The status is checked as in thread mode.
bool StartRegistersInInterrupt() {
	if (view.Start() != ResultStatus::ok) {
		return false;
	}
	return true;
}
```

## The adapter's error

An adapter error ends the transfer it is in, and no stop follows it. The view drops the write being received, so it is not committed by
the next match, and then calls `onError`. The example below sets the hook before `Start()`.

```cpp
#include <Protocols/I2cRegister/I2cRegisterView.h>

// The port's I2C contract, as a stand-in: the error type and the members the view calls.
struct Port {
	enum class Error { None, OverUnderRun };


	template<typename Handler>
	void SetOnSlaveAddressMatch(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveRead(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveWrite(const Handler&) {
	}


	template<typename Handler>
	void SetOnSlaveStop(const Handler&) {
	}


	template<typename Handler>
	void SetOnError(const Handler&) {
	}


	ResultStatus SetSlaveListen(bool) {
		return ResultStatus::ok;
	}


	bool SupportsSlaveHold() const {
		return true;
	}


	ResultStatus HoldSlave() {
		return ResultStatus::ok;
	}


	ResultStatus ReleaseSlave() {
		return ResultStatus::ok;
	}
};


enum class Register : uint16 {
	setpoint = 0x0000,
	level = 0x0002
};


uint8 setpoint = 0;
uint16 level = 0;
uint32 adapterErrors = 0;
Port::Error lastError = Port::Error::None;


bool CheckSetpoint(uint8 value) {
	return value <= 100;
}


using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::setpoint>(Variable(&setpoint, &CheckSetpoint)).I2c(0x00)
		.Entry<Register::level>(Variable(&level)).ReadOnly().I2c(0x02);
}>;


void OnAdapterError(Port::Error errorType) {
	adapterErrors++;
	lastError = errorType;
}


Port port;
I2cRegisterView<Registers, Port> view(port);


bool StartWithErrorHook() {
	view.onError = &OnAdapterError;   // set before Start: Start takes the adapter's error slot
	if (view.Start() != ResultStatus::ok) {
		return false;
	}
	return true;
}
```

## Wire format

A write is the pointer bytes, then the data. A read starts at the pointer.

- A write with only the pointer sets the pointer. It commits nothing and counts nothing.
- A write with data is committed as one batch: the data is cut into the values it covers, from the pointer upward, and written with
  the map's `WriteBatch`. A batch that fails its checks writes nothing: `WriteBatch` checks every record before it stores one, so a
  value out of its range leaves all of them unchanged. A set function that fails during the stores stops the batch, and the records
  before it stay written, as `WriteBatch` documents (`Utilities/Data/RegisterMap/RegisterMapBinding.h`). The view does not undo them.
- A write is dropped whole, and counts in `DroppedWrites`, when the data does not cover whole values, starts inside a value, reaches
  an address with no value, or is longer than `MaxTransaction`. A write with less than a full pointer is also dropped, and leaves the
  pointer alone.
- A write that an adapter error ends is dropped whole, and counts in `DroppedWrites`. Its bytes are not committed, even when they form
  whole values, and `onError` runs after the drop.
- A read fills its send buffer at the address match, from the pointer upward, one batch read per value. A byte with no value is `0xFF`,
  and so is a byte past `MaxTransaction`. The pointer does not move after a read.
- The pointer is set by the most recent write that has a full pointer. A write dropped after a refused hold does not set the pointer,
  because its bytes are never stored.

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
