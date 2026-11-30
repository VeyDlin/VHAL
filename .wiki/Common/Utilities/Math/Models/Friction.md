# Friction

The friction torque of a rotating shaft, shared by the plants of the Simulation folder and by the compensation blocks: viscous and Coulomb, as the rotor's equation has them.

```cpp
#include <Utilities/Math/Models/Friction.h>
```

The equation (Krause, Wasynczuk, Sudhoff and Pekarek, Analysis of Electric Machinery and Drive Systems, the mechanical equation of motion):

    tau_f = b w + tc sign(w)

`b` is the viscous coefficient (N m s/rad), `tc` the Coulomb torque (N m) and `w` the speed (rad/s). The Coulomb term is zero at standstill, so the model has no stiction. A block with no Coulomb friction passes zero for `tc`.

`Models::FrictionTorque<T>(viscous, coulomb, speed)` returns the torque of the equation in the type `T` (float or double). The sign is `MathUtilities::Sign`.

```cpp
#include <Utilities/Math/Models/Friction.h>

float Drag(float speed) {
	return Models::FrictionTorque<float>(0.01f, 0.05f, speed);
}

double Brake(double speed) {
	return Models::FrictionTorque<double>(0.0, 0.1, speed);
}
```

The [Rotor](../Simulation/Mechanics/Rotor.md) subtracts this torque from the drive torque, and the [TwoMassShaft](../Simulation/Mechanics/TwoMassShaft.md) subtracts its viscous terms through the same function with a zero Coulomb term.

## Size

The function is inlined at each call. It has one multiply, one add and the sign, and takes no storage.
