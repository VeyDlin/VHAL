# Friction

The friction torque of a rotating shaft, shared by the plants of the Simulation folder and by the compensation blocks: viscous and Coulomb, as the rotor's equation has them.

```cpp
#include <Utilities/Math/Models/Friction.h>
```

The equation (Krause, Wasynczuk, Sudhoff and Pekarek, Analysis of Electric Machinery and Drive Systems, the mechanical equation of motion):

    tau_f = b w + tc sign(w)

`b` is the viscous coefficient, `tc` the Coulomb torque (N m) and `w` the speed. The equation has no units of its own: the caller's units hold, and with `b` in N m per unit of `w` the torque is in N m. The rotor uses rad/s. The Coulomb term is zero at standstill, so the model has no stiction. A block with no Coulomb friction passes zero for `tc`.

`Models::FrictionTorque<T>(viscous, coulomb, speed)` returns the torque of the equation in the type `T` (float or double). The sign is `MathUtilities::Sign`. The functions take no IQ: the product `b w` of an IQ type saturates without a refusal when it leaves the range, so an IQ friction term is not offered until its range is checked.

```cpp
#include <Utilities/Math/Models/Friction.h>

float Drag(float speed) {
	return Models::FrictionTorque<float>(0.01f, 0.05f, speed);
}

double Brake(double speed) {
	return Models::FrictionTorque<double>(0.0, 0.1, speed);
}
```

`Models::ViscousTorque<T>(viscous, speed)` returns the viscous term, `b w`, and `Models::CoulombTorque<T>(coulomb, speed)` returns the Coulomb term, `tc sign(w)`. The sum of the two is `FrictionTorque`. A plant that subtracts the terms one after the other calls the two terms, so its subtractions keep their order.

```cpp
#include <Utilities/Math/Models/Friction.h>

float Viscous(float speed) {
	return Models::ViscousTorque<float>(0.01f, speed);
}

double Coulomb(double speed) {
	return Models::CoulombTorque<double>(0.1, speed);
}
```

The [Rotor](../Simulation/Mechanics/Rotor.md) subtracts the two terms from the drive torque in that order, and the [TwoMassShaft](../Simulation/Mechanics/TwoMassShaft.md) subtracts its viscous term with `ViscousTorque`.

`Models::SmoothSign<T>(speed, band)` is the sign with a linear band of half-width `band` (in the speed's unit): the plain sign outside the band, and `speed / band` inside it, so the function is continuous. `Models::StaticTorque<T>(viscous, coulomb, speed, band)` is the viscous term plus the Coulomb term with `SmoothSign`; with a band of zero it equals `FrictionTorque`. The [friction compensation](../Compensation/Friction.md) uses both. The plant keeps the plain sign.

## Size

The functions are inlined at each call. The viscous term is one multiply, the Coulomb term is one multiply and the sign, and the functions take no storage.
