# I2C register view

A device serves a bound [RegisterMap](../../Utilities/Data/RegisterMap/RegisterMap) as the registers of an I2C slave. A master
writes a register pointer and data, or writes the pointer and reads from it. The view works through any adapter's slave mode.

| Header | What it gives | Page |
|---|---|---|
| `I2cRegisterView.h` | `I2cRegisterView<Bound, Adapter, Order, AddressWidth, MaxTransaction, CommitInInterrupt>`, the slave register view | [I2cRegisterView](I2cRegisterView) |
| `I2cRegisterRemote.h` | `I2cRegisterRemote<Map, Bus, Order, AddressWidth>`, the master's typed reads and writes of a map, by id | [I2cRegisterRemote](I2cRegisterRemote) |

A slave with two values, a pointer of one byte, and a commit in a thread. The port is a stand-in with the adapter's slave contract: a
board's `I2cAdapterG4` has the same members, and takes its place.

```cpp
#include <Protocols/I2cRegister/I2cRegisterView.h>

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


bool CheckSetpoint(uint8 value) {
	return value <= 100;
}


using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::setpoint>(Variable(&setpoint, &CheckSetpoint)).I2c(0x00)
		.Entry<Register::level>(Variable(&level)).ReadOnly().I2c(0x02);
}>;


Port port;
I2cRegisterView<Registers, Port> view(port);


// Start returns notSupported in thread mode on a port that cannot hold the bus, so the caller checks the status.
bool StartRegisters() {
	if (view.Start() != ResultStatus::ok) {
		return false;
	}
	return true;
}
```

`Start()` returns `notSupported` in thread mode when the port cannot hold the bus. A port that cannot hold serves in interrupt mode, with
`CommitInInterrupt` set to `true`; the [view page](I2cRegisterView) has that form.

The view needs the adapter's slave contract: the four slave callbacks, `SetSlaveListen`, `SupportsSlaveHold`, `HoldSlave` and
`ReleaseSlave`, and `SetOnError` for the adapter's error. A port that cannot hold the bus serves only in interrupt mode.
