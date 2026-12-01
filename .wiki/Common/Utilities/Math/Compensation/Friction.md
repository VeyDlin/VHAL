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

## The Stribeck curve

`Stribeck(staticTorque, stribeckSpeed, exponent)` replaces the Coulomb term with the Stribeck curve, which falls from the static torque at standstill toward the Coulomb torque as the speed grows:

    F(v) = Fc + (Fs - Fc) exp(-|v / vs|^delta)
    tau  = F(v) s(v) + Fv v

`Fs` is the static torque, N m, `vs` the Stribeck speed in turns/s, and `delta` the exponent, an `int` that must be 1 or 2. Any other exponent is refused at build time with `Friction: Stribeck exponent must be 1 or 2`. The equation is Olsson's static model with the Stribeck curve (thesis, Eq. (2.6) and (2.7), printed p. 28, and the static form (3.3), printed p. 47), with the sign `s(v)` smoothed by the band as above. Canudas de Wit, Olsson, Astrom and Lischinsky (IEEE TAC 40(3), 1995, Eq. (4), printed p. 420) give the same curve with `delta = 2`, and that is the value of the owner's configuration. `delta = 1` is the exponential form that the thesis lists with Tustin (1947), printed p. 28. The thesis does not prescribe a value: it says the choice depends on the application and comes from simple experiments (printed p. 28).

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using FrictionStribeck = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(0.01f)
		.Stribeck(0.015f, 1.0f, 2);
}>;


float Compensate(FrictionStribeck& friction, float speedTurnsPerSecond) {
	return friction.Compensate(speedTurnsPerSecond);
}
```

The Stribeck torque needs a Coulomb torque (it is the base of the curve), `Fs` must not be below `Fc`, the Stribeck speed must be positive, and the exponent must be 1 or 2. `SetStribeck(value)` refuses a value below the Coulomb torque (`invalidParameter`), and `SetCoulomb` refuses a value above the static torque. The number type is `float` or `double`; the IQ form waits for its range check.

The Stribeck curve uses no C library function. The power is one product (`delta = 1`) or two (`delta = 2`), and the exponential is `ConstexprMath::Exponential`, whose relative error against `std::exp` is below `1e-6` for `float` over |x| <= 80 (its wiki page). Its absolute error on the curve is at most about `2e-8` N m for the static torque of 0.015 N m, as the test derives. The curve's size is in its own row.

## Size

The sizes are measured by `SizeProfiles.cmake` at `-Os`, each row the image of the probe minus the image of an entry with no block. The M4 hard row is the single-precision FPU of the part; the M4 soft row is the same part with the soft-float library; M0+ has no FPU. The RAM is zero in every row: the friction block has no state of its own, and the Stribeck curve uses no library that reserves RAM.

| Configuration | Cortex-M4, hard float (text, bytes) | Cortex-M4, soft float (text) | Cortex-M0+ (text) | RAM |
|---|---|---|---|---|
| `Coulomb(0.01f)` | 60 | 756 | 1432 | 0 |
| `Coulomb(0.01f).Viscous(0.002f).Band(1.0e-3f)` | 88 | 768 | 1440 | 0 |
| `Coulomb(0.01f).Stribeck(0.015f, 1.0f, 2)` | 304 | 1164 | 3140 | 0 |

The viscous term and the band add 28 bytes of hard-float code over the Coulomb-only form. The Stribeck curve adds 216 bytes of hard-float text over the viscous and band row. The earlier form, with the C library's `exp` and `pow`, cost 780 bytes of hard-float text and 392 bytes of RAM for the same configuration. The `LuGre` module is not in this table yet: it is measured when it is added.
