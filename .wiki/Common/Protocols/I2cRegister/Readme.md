# I2C register view

A device serves a bound [RegisterMap](../../Utilities/Data/RegisterMap/RegisterMap) as the registers of an I2C slave. A master
writes a register pointer and data, or writes the pointer and reads from it. The view works through any adapter's slave mode.

| Header | What it gives | Page |
|---|---|---|
| `I2cRegisterView.h` | `I2cRegisterView<Bound, Adapter, Order, AddressWidth, MaxTransaction, CommitInInterrupt>`, the slave register view | [I2cRegisterView](I2cRegisterView) |
| `I2cRegisterRemote.h` | `I2cRegisterRemote<Map, Bus, Order, AddressWidth>`, the master's typed reads and writes of a map, by id | [I2cRegisterRemote](I2cRegisterRemote) |

A slave with two values, a pointer of one byte, and a commit in a thread:

```cpp
using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::setpoint>(Variable(&setpoint, &CheckSetpoint)).I2c(0x00)
		.Entry<Register::level>(Variable(&level)).ReadOnly().I2c(0x02);
}>;

I2cAdapterG4 port(I2C1);
I2cRegisterView<Registers, I2cAdapterG4> view(port);

view.Start();
```

The view needs the adapter's slave contract: the four slave callbacks, `SetSlaveListen`, `SupportsSlaveHold`, `HoldSlave` and
`ReleaseSlave`. A port that cannot hold the bus serves only in interrupt mode.
