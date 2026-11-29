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

The voltage limit is set per unit of the bus. The setter refuses a value above the linear range of the modulator, and keeps the previous limit:

```cpp
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Result/ResultStatus.h>

using IdPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<IdPid, IdPid>()
		.Decoupling(0.02, 0.03, 0.02, 5000.0, 24.0).FieldWeakening().SinePwm();
}>;

Drive drive;

// The linear range of the sine PWM is 1/2: 0.4 is accepted, and 0.6 is refused as outOfRange, keeping the limit at 0.4.
ResultStatus SetLimits() {
	drive.SetVoltageLimit(0.4f);
	return drive.SetVoltageLimit(0.6f);
}
```

## Method

- `FieldWeakening()`: adds the option. It is given once (`FOC: FieldWeakening is given twice`), and needs CurrentLoop
  (`FOC: FieldWeakening needs CurrentLoop`) and Decoupling (`FOC: FieldWeakening needs Decoupling`).
- `SetVoltageLimit(T perUnit)`: the voltage limit, per unit of the bus. It returns `ResultStatus`: a NaN or a negative value is
  `invalidParameter`. A value beyond the range of the number type, or above the linear range of the modulator (1/2 with the sine PWM,
  1/sqrt3 with the space vector), is `outOfRange`. Either keeps the previous limit. Zero is a valid limit. The initial limit is the
  linear limit of the modulator.
- `VoltageLimited() const`: true when a bound acted on the last tick, on the q reference or on the d reference. It reads false after a
  stopped or non-finite tick.

## Equations

The stationary dq voltage equations of a permanent-magnet machine with no resistance (Krause, Wasynczuk, Sudhoff and Pekarek,
*Analysis of Electric Machinery and Drive Systems*) give a voltage vector of the flux and current terms times the electrical speed `w`,
whose magnitude is at most the limit `L` times the bus voltage. The Decoupling coefficients are per unit of the bus and per turn of a
tick: `crossQd = 2 pi fs Ld / Vbus`, `crossPsi = 2 pi fs psi / Vbus`, `crossD = 2 pi fs Lq / Vbus`. With the electrical speed `s` of the
tick (turns), the limit is

    (crossQd id + crossPsi)^2 + (crossD iq)^2 <= M^2,    M = L / |s|.

The tick bounds the references as follows.

- The q reference is limited to `+-M / crossD`. With that limit the radicand below is not negative, so no imaginary root is taken.
- The d reference is limited to `[centre - R / crossQd, centre + R / crossQd]`, with `centre = -crossPsi / crossQd` and
  `R = sqrt(M^2 - (crossD iq)^2)`, where `iq` is the limited q reference.

The speed is the wrapped change of the electrical angle of the tick, from the previous angle that the loop keeps for the decoupling
(`WrapTurns`). The sign of the speed does not matter, because `M` uses `|s|`.

The order within a tick: the field weakening bounds are formed from the q reference the caller set; [Mtpa](Mtpa.md), when it is given,
clamps the q reference to the q bound and takes its d reference from that value; then CurrentLoop applies the q bound and the d bound.

## First tick

The first tick after build, after `Reset()` or after `Start()` has no previous angle, so its speed is zero: no bound applies on it, and
the decoupling adds no term on it. A shaft that is steady when the loop starts is therefore not limited on that tick.

## What the limit does not change

The limited references are used for the tick only. The references that the caller set with `SetCurrentReference`, and the q
reference that a [SpeedLoop](../Outer/SpeedLoop.md) writes, are not changed. The next tick applies the limit again to them.

At zero speed (the first tick after build, Reset or Start, or a stopped shaft) no bound applies.

## Range

The q bound and the d bound are checked separately. A bound whose value leaves the range of the number type is left off, and the other
bound still applies. The bound is never saturated to the range. The radius `M` is not formed in the number type: the IQ bounds are
formed from wide quantities, so a radius beyond the range (a speed of 5e-4 turns at a limit of 0.1 gives `M = 200`, beyond the 128 of
IQ<24>) does not by itself leave a bound off. The q bound is then `M / crossD`, and the d bound is `centre -+ R / crossQd`, each left
off only when its own value is beyond the range. The d bound is left off when either of its ends is beyond the range.

The centre `-crossPsi / crossQd` of an IQ is held as a wide value, so a centre beyond the range (for example -2500 A for a motor with
`psi` 0.02 Wb and `Ld` 8 uH) is accepted, and the d bound is then left off unless one of its ends is in the range. The speed is at
most half a turn per tick (`WrapTurns`).

The builder checks the coefficients: the reciprocals of `crossD` and `crossQd` must be within the range (`FOC: FieldWeakening's
coefficient is beyond the range of the number type`), since the tick forms their products as raw values. A motor whose `Lq` is so
small that `1 / crossD` is beyond the range of the number type (128 for IQ<24>) is refused at build.

## Motor constants

The limit takes its constants from the Decoupling option, the one place of the dq loop where the motor's `Ld`, `Lq` and `psi` are given
with the sample rate and the bus voltage. [Mtpa](Mtpa.md) takes its constants from the same option when it is given with `Mtpa()`; the
loop then holds one set of motor constants.
