# Friction

`Compensation::Friction`: the static friction torque of a shaft as a feedforward. The controller adds this torque, divided by the torque constant, to the speed loop's output, so the loop does not have to reject the friction itself. The equation is the one of the [Friction model](../Models/Friction.md), with a smoothed sign near zero speed. The plant's rotor and the compensation share that equation.

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f);
}>;


float Torque(Friction& friction, float speedTurns) {
	return friction.Compensate(speedTurns);
}
```

The configuration is a captureless lambda that returns a `FrictionBuilder`. The number type is `float` or `double`; the IQ form waits for its range check.

## The equation

With `v` the speed in turns per second and `band` the half-width of the band, in the same unit:

    tau_f(v) = Fv v + Fc s(v)

where `s(v)` is the sign of `v` outside the band (`|v| >= band`), and `v / band` inside it. The sign is linear inside the band, so it is continuous at the band's edges and zero at zero speed. With no band the sign is the plain sign of the [plant's rotor](../Simulation/Mechanics/Rotor.md), and the compensation is the plant's own friction. The equation has no Stribeck term yet: the Stribeck curve is a later module of this block.

`Compensate` takes the speed in turns per second, the loop's unit, and does not convert it: the equation has no units of its own, so the caller's unit holds. The coefficients are in the same unit: `Fc` (Coulomb) in N m, `Fv` (viscous) in N m per turn/s, and `band` in turns/s.

## Configuration

Each module is a builder call. A module that is not called is absent from the object and from the image.

| Call | Meaning | Unit |
|---|---|---|
| `Coulomb(torque)` | The sign term | N m, not negative |
| `Viscous(coefficient)` | The term proportional to speed | N m per turn/s, not negative |
| `Band(width)` | The linear band around zero speed; needs `Coulomb` | turns/s, positive |

The rules are checked on the finished builder. A compensation needs `Coulomb` or `Viscous`, a `Band` needs `Coulomb` (a band with no sign term does nothing), a negative coefficient and a zero band are refused, and each message names this class.

The smallest configuration is one line:

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f);
}>;
```

The largest configuration of this build adds the viscous term and the band:

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(0.01f)
		.Viscous(0.002f)
		.Band(1.0e-3f);
}>;
```

## Setters

A setter exists only when its module is configured (C3). A refused value returns `ResultStatus` and keeps the old value (R1): a NaN or a negative value is `invalidParameter`, and a value above the range of the number type is `outOfRange`.

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <Utilities/Result/ResultStatus.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Viscous(0.002f);
}>;


ResultStatus Retune(Friction& friction, float coulomb) {
	return friction.SetCoulomb(coulomb);
}
```

| Setter | Needs | Refuses |
|---|---|---|
| `SetCoulomb(torque)` | `Coulomb` | NaN or negative: `invalidParameter`; above range: `outOfRange` |
| `SetViscous(coefficient)` | `Viscous` | as `SetCoulomb` |
| `SetBand(width)` | `Band` | zero, negative or NaN: `invalidParameter`; above range: `outOfRange` |

## Use in the loop

The torque is an N m value. The speed loop takes a current, so the torque is divided by the torque constant before it becomes the speed loop's feedforward:

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Viscous(0.002f);
}>;


float FeedforwardCurrent(const Friction& friction, float speedTurns, float torqueConstant) {
	return friction.Compensate(speedTurns) / torqueConstant;
}
```

## Size

The sizes are measured by `SizeProfiles.cmake` at `-Os`, each row the image of the probe minus the image of an entry with no block. The M4 hard row is the single-precision FPU of the part; the M4 soft row is the same part with the soft-float library; M0+ has no FPU. The RAM is zero in every row: the friction block has no state and calls no library function that keeps an error state.

| Configuration | Cortex-M4, hard float (text, bytes) | Cortex-M4, soft float (text) | Cortex-M0+ (text) |
|---|---|---|---|
| `Coulomb(0.01f)` | 60 | 756 | 1432 |
| `Coulomb(0.01f).Viscous(0.002f).Band(1.0e-3f)` | 88 | 768 | 1440 |

The viscous term and the band add 28 bytes of hard-float code over the Coulomb-only form. The `Stribeck` and `LuGre` modules are not in this table yet: they are measured when they are added.
