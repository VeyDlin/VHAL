# TorqueSource

A torque-driven input: a plant block that stands in for a motor. Its command is the drive torque the rotor receives, N m, and the command holds until it is set again. A chain with a `TorqueSource` and a `Rotor` closes a loop on torque, with no motor model. A load, a road or a two-mass shaft takes the place of the rotor in the same way.

```cpp
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
```

The block takes no parameters and has no states. It publishes its command on the bus at stage 0, so the rotor reads it in the same period. The plant counts it as the motor of the chain, so the rotor's motor rule holds: a chain has one motor or one torque source, not both.

```cpp
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
#include <Utilities/Math/Simulation/Plant.h>

using Drive = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Rotor>()
			.Inertia(0.5)
			.Viscous(0.4)
		.Add<Simulation::TorqueSource>()
			.Command(2.0)
		.Substeps(20);
}>;

void Run() {
	Drive plant;
	plant.Get<Simulation::TorqueSource>().SetCommand(1.0);
	plant.Advance(0.01);
}
```

- `SetCommand(value)`: the drive torque, N m. The plant's `Command` builder step sets the initial value.
- `Command()`: the drive torque as last set.

With a viscous coefficient `b` and an inertia `J`, the rotor's speed from rest under a constant command `Te` is `(Te / b)(1 - exp(-b t / J))`, which the plant reproduces (the test of the block checks it with and without a constant load).

## Size

The block holds one value, the command, and its signal is one value on the bus.
