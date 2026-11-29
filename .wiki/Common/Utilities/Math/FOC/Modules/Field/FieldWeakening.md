# FieldWeakening

Field weakening: the d-axis current reference is limited so that the stationary voltage stays inside a voltage limit at the electrical
speed of the tick. It is a bound on the references of [CurrentLoop](../Torque/CurrentLoop.md), applied on each tick. Header:
`Common/Utilities/Math/FOC/Modules/Field/FieldWeakening.h`. It needs CurrentLoop and [Decoupling](../Option/Decoupling.md), whose
coefficients are the motor's constants of the limit.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using IdPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// fs = 5 kHz, Ld = 20 mH, Lq = 30 mH, psi = 20 mWb, Vbus = 24 V.
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<IdPid, IdPid>()
		.Decoupling(0.02, 0.03, 0.02, 5000.0, 24.0).FieldWeakening().SinePwm();
}>;

Drive drive;

void Step(IQ<24, 64> mechanical, IQ<24, 64> phaseA, IQ<24, 64> phaseB) {
	drive.SetMechanicalAngle(mechanical).SetPhaseCurrents(phaseA, phaseB).Resolve();
	if (drive.VoltageLimited()) {
		// the d or q reference was limited on this tick
	}
}
```

## Method

- `FieldWeakening()`: adds the option. It is given once (`FOC: FieldWeakening is given twice`), and needs CurrentLoop
  (`FOC: FieldWeakening needs CurrentLoop`) and Decoupling (`FOC: FieldWeakening needs Decoupling`).
- `SetVoltageLimit(T perUnit)`: the voltage limit, per unit of the bus. It returns `ResultStatus`: a NaN or a negative value is
  `invalidParameter`, a value beyond the range of the number type is `outOfRange`, and either keeps the previous limit. Zero is a valid
  limit. The initial limit is the linear limit of the modulator: 1/2 with the sine PWM, 1/sqrt3 with the space vector.
- `VoltageLimited() const`: true when a bound acted on the last tick, on the q reference or on the d reference.

## Equations

With no resistance, the stationary voltage vector is the flux and current terms times the electrical speed `w`, and its magnitude is
at most `L Vbus`, the limit `L` in volts. The Decoupling coefficients are per unit of the bus and per turn of a tick:
`crossQd = 2 pi fs Ld / Vbus`, `crossPsi = 2 pi fs psi / Vbus`, `crossD = 2 pi fs Lq / Vbus`. With the electrical speed `s` of the tick
(turns), the limit is

    (crossQd id + crossPsi)^2 + (crossD iq)^2 <= M^2,    M = L / |s|.

The tick bounds the references as follows.

- The q reference is limited to `+-M / crossD`. With that limit the radicand below is not negative, so no imaginary root is taken.
- The d reference is limited to `[centre - R / crossQd, centre + R / crossQd]`, with `centre = -crossPsi / crossQd` and
  `R = sqrt(M^2 - (crossD iq)^2)`, where `iq` is the limited q reference.

The speed is the wrapped change of the electrical angle of the tick, from the previous angle that the loop keeps for the decoupling
(`WrapTurns`). The sign of the speed does not matter, because `M` uses `|s|`.

## What the limit does not change

The limited references are used for the tick only. The references that the caller set with `SetCurrentReference`, and the q
reference that a [SpeedLoop](../Outer/SpeedLoop.md) writes, are not changed. The next tick applies the limit again to them.

At zero speed (the first tick, or a stopped shaft) no bound applies.

A bound that leaves the range of the number type is not binding: when the radius `M` or its square is beyond the range, the bound is
skipped and no reference is limited by it. The bound is never saturated to the range.

The builder checks the coefficients: the reciprocals of `crossD` and `crossQd`, and the centre plus the largest half width, are within
the range (`FOC: FieldWeakening's coefficient is beyond the range of the number type`). A motor whose `Lq` is so small that `1 / crossD`
is beyond the square root of the range is refused at build.

## Motor constants

The limit takes its constants from the Decoupling option, the one place of the dq loop where the motor's `Ld`, `Lq` and `psi` are given
with the sample rate and the bus voltage. [Mtpa](Mtpa.md), which takes `psi`, `Ld` and `Lq` in its own builder call, is not checked
against Decoupling: when a loop has both, the two must describe the same motor.
