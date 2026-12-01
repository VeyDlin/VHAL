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

The configuration is a captureless lambda that returns a `FrictionBuilder`. The number type is `float` or `double`. There is no IQ form: the viscous product and the Stribeck and LuGre products take a speed that the configuration does not bound, so a product can leave the IQ range at run time, and the range check cannot refuse it at build time. An IQ product saturates without a refusal (`Models/Friction.h`), so the block stays floating point.

## The equation

With `v` the speed in turns per second and `band` the half-width of the band, in the same unit:

    tau_f(v) = Fv v + Fc s(v)

where `s(v)` is the sign of `v` outside the band (`|v| >= band`), and `v / band` inside it. The sign is linear inside the band, so it is continuous at the band's edges and zero at zero speed. With no band the sign is the plain sign of the [plant's rotor](../Simulation/Mechanics/Rotor.md), and the compensation is the plant's own friction. With the Stribeck module, the static torque is the Stribeck curve, described below.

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

A configuration with the viscous term and the band:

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

A setter exists only when its module is configured. A refused value returns `ResultStatus` and keeps the old value: a NaN or a negative value is `invalidParameter`, and a value above the range of the number type is `outOfRange`.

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

`Fs` is the static torque, N m, `vs` the Stribeck speed in turns/s, and `delta` the exponent, an `int` that must be 1 or 2. Any other exponent is refused at build time with `Friction: Stribeck exponent must be 1 or 2`. The equation is Olsson's static model with the Stribeck curve (thesis, Eq. (2.6) and (2.7), printed p. 28, and the static form (3.3), printed p. 47), with the sign `s(v)` smoothed by the band as above. Canudas de Wit, Olsson, Astrom and Lischinsky (IEEE TAC 40(3), 1995, Eq. (4), printed p. 420) give the same curve with `delta = 2`, the value the examples of this page use. `delta = 1` is the exponential form that the thesis lists with Tustin (1947), printed p. 28. The thesis does not prescribe a value: it says the choice depends on the application and comes from simple experiments (printed p. 28).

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

The Stribeck torque needs a Coulomb torque (it is the base of the curve), `Fs` must not be below `Fc`, the Stribeck speed must be positive, and the exponent must be 1 or 2. `SetStribeck(value)` refuses a value below the Coulomb torque (`invalidParameter`), and `SetCoulomb` refuses a value above the static torque. The number type is `float` or `double`; there is no IQ form, for the reason given at the start of the page.

The Stribeck curve uses no C library function. The power is one product (`delta = 1`) or two (`delta = 2`), and the exponential is `ConstexprMath::Exponential`, whose relative error against `std::exp` is below `1e-6` for `float` over |x| <= 80 (its wiki page). Its absolute error on the curve is at most about `2e-8` N m for the static torque of 0.015 N m, as the test derives. The curve's size is in its own row.

## The LuGre bristle

`LuGre(stiffness, damping)` adds the bristle state of the LuGre model. With `FixedRate(hertz)`, each call of `Compensate` is one tick: the bristle is stepped by one tick at the speed of the call, and the torque of that tick is returned. The model is Canudas de Wit, Olsson, Astrom and Lischinsky (IEEE TAC 40(3), 1995, Eqs. (1) and (3)), and Olsson's thesis (1996, Eqs. (3.1) and (3.2), printed pp. 46 and 47):

    dz/dt = v - sigma0 |v| z / F(v)
    tau   = sigma0 z + sigma1 dz/dt + Fv v

`F(v)` is the Stribeck curve of the `Stribeck` module, and `Fv` the viscous coefficient of the `Viscous` module. The sources write the viscous coefficient of the LuGre torque as sigma2, and it is not given again: the `Viscous` module is that term. The bristle `z` is in turns, `sigma0` is in N m per turn, and `sigma1` in N m s per turn. The thesis's sigma0 g(v) is `F(v)`, so `g(v) = F(v) / sigma0` and the rate `|v| / g(v)` is `sigma0 |v| / F(v)`.

The values below are the thesis Table 3.1 set, named as such (printed p. 59, simulation units, no physical unit stated): `Fc = 1`, `Fs = 2`, `vs = 0.01`, `Fv = 0.4`, `sigma0 = 10^5`, `sigma1 = 2 sqrt(10^5)`. The TAC95 Table I values are a different set and are not mixed in.

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using FrictionLuGre = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Viscous(0.4f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, 632.46f)
		.FixedRate(1000);
}>;


float Compensate(FrictionLuGre& friction, float speedTurnsPerSecond) {
	return friction.Compensate(speedTurnsPerSecond);
}
```

`Reset()` sets the bristle to zero, the state of rest from rest. A NaN speed, such as a failed sensor reading, sets the bristle to NaN, and the state keeps the NaN until `Reset()` is called. The method exists only with the LuGre module.

```cpp
#include <Utilities/Math/Compensation/Friction/Friction.h>


using FrictionLuGre = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Viscous(0.4f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, 632.46f)
		.FixedRate(1000);
}>;


void ResetLuGre(FrictionLuGre& friction) {
	friction.Reset();
}
```

The LuGre module needs a Coulomb torque above zero and a Stribeck curve, since the curve is the rate of the bristle, and it needs `FixedRate`, since the bristle is a state stepped per tick. Refused, each with its message: `LuGre needs Coulomb and Stribeck`, `LuGre needs Coulomb above zero` (the rate divides by `F(v)`, which is at least the Coulomb torque), `LuGre sigma0 must be positive`, `LuGre sigma1 must not be negative`, `LuGre needs FixedRate`, and `FixedRate needs LuGre` (the static model has no state). A `Band` with LuGre is refused as `LuGre has no sign term: remove Band`: the LuGre rate is `|v|` over the curve, which is continuous at zero speed, so a band would do nothing. `SetCoulomb` refuses zero with LuGre.

Each step is the exact solution of the bristle equation for a speed held over the tick, with `a = sigma0 |v| / F(v)` and `h = 1 / rate`:

    z' = z e^(-a h) + v h (1 - e^(-a h)) / (a h)

The factor `(1 - e^(-x)) / x` is `ConstexprMath::Expm1` and `e^(-x)` is `ConstexprMath::Exponential`, so no library code is linked. The step is stable for every `a`: a stiff bristle, where `a h` is far above one (the thesis values give `a h = 50` at 0.5 turns/s and a 1 kHz tick), does not diverge, where an explicit step would. The only approximation is the speed's change inside one tick.

Passivity is not checked by the builder, since it depends on the speed. Thesis Property 3.3 (printed p. 55) gives, for the friction model without the viscous term, dissipativity when `0 <= sigma1(v) <= 4 sigma0 g(v) / |v|`. With `sigma0 g(v) = F(v)` this bound reads `sigma1 <= 4 F(v) / |v|`. The bound is derived here from the property and is not stated in the sources as a condition of the block. With the Table 3.1 damping, `sigma1 = 632`, the bound holds only below about `4 F / 632`, which is about 0.006 turns/s at `F = Fc`, so the Table 3.1 damping is outside the bound over most of its speed range. The thesis's velocity-dependent damping (Eq. (3.8)) is not implemented here.

The bristle's float error is covered by the test: a constant-speed transient and a stiff reversal are checked against the closed form `z* + (z0 - z*) e^(-a t)`, with `z* = sign(v) F(v) / sigma0`, and the bound is derived in the test comment.

## Context

`Compensate` is called once per tick, and it reads and then writes the bristle of the LuGre module. The setters write one value each, so the tick reads the old or the new value. `Reset` is not atomic with the tick: a `Reset` between the read and the write of the bristle in one tick is lost, because the tick writes its own result back. The block does not lock, so `Reset` is called from the tick's context, or the tick is held while it runs.

## Size

The sizes are measured by `SizeProfiles.cmake` at `-Os`, each row the image of the probe minus the image of an entry with no block. The M4 hard row is the single-precision FPU of the part; the M4 soft row is the same part with the soft-float library; M0+ has no FPU. The RAM column is the data and bss of the image, and it is zero in every row: the friction object is not a static, so its state is not in the image, and the Stribeck curve uses no library that reserves RAM.

The state of an instance is the state of its modules: the Coulomb torque, the viscous coefficient, the band width, the Stribeck static torque, speed and exponent, and the LuGre sigmas, tick and bristle. A module the configuration does not have takes no bytes. The sizes below are `sizeof` of the instance, measured on the host, where `float` and `int` are 4 bytes as on every target.

| Configuration | Instance (bytes) |
|---|---|
| `Coulomb(1.0f)` | 4 |
| `Viscous(0.4f)` | 4 |
| `Coulomb(1.0f).Viscous(0.4f)` or `Coulomb(1.0f).Band(0.5f)` | 8 |
| `Coulomb(1.0f).Stribeck(2.0f, 0.01f, 2)` | 16 |
| `Coulomb(1.0f).Viscous(0.4f).Stribeck(2.0f, 0.01f, 2).LuGre(1.0e5f, 632.46f).FixedRate(1000)` | 36 |

| Configuration | Cortex-M4, hard float (text, bytes) | Cortex-M4, soft float (text) | Cortex-M0+ (text) | RAM (image) |
|---|---|---|---|---|
| `Coulomb(0.01f)` | 60 | 756 | 1432 | 0 |
| `Coulomb(0.01f).Viscous(0.002f).Band(1.0e-3f)` | 88 | 768 | 1440 | 0 |
| `Coulomb(0.01f).Stribeck(0.015f, 1.0f, 2)` | 304 | 1164 | 3140 | 0 |
| `Coulomb(1.0f).Viscous(0.4f).Stribeck(2.0f, 0.01f, 2).LuGre(1.0e5f, 632.46f).FixedRate(1000)` | 476 | 1376 | 3352 | 0 |

The viscous term and the band add 28 bytes of hard-float code over the Coulomb-only form. The Stribeck curve adds 216 bytes of hard-float text over the viscous and band row. The LuGre module adds 172 bytes of hard-float text over the Stribeck row. Its state is not in the image either: an instance of the last row is 36 bytes, the bristle among them, and the caller's object carries it.
