# SensorlessSmo

The electrical angle of a PMSM without a position sensor, from a sliding mode current observer. The observer estimates the back EMF
from the stator voltage and the two-phase current, and its angle is the angle of the back EMF. The observer's angle lags the electrical
angle by a phase that depends on the speed; the module removes that lag with the observer's transfer, read from a table at each speed
period. The module is the angle source of a loop, or the run source of a [handover](Handover.md) from `OpenLoop`. Without a handover a loop has one
of `AbsoluteSensor`, `ResolverAngle`, `OpenLoop` or `SensorlessSmo`.
It needs `CurrentSense`. Header: `Common/Utilities/Math/FOC/Modules/Angle/SensorlessSmo.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>()
		.SensorlessSmo(FOC::SmoConfig{
			.sampleRate = 20000.0,
			.voltageBase = 24.0,
			.currentBase = 10.0,
			.resistance = 0.515,
			.inductance = 0.286e-3,
			.slidingGain = 0.5,
			.filterGain = 0.25,
			.errorLimit = 0.5,
			.fluxLinkage = 2.41e-3,
			.convergedFraction = 0.5,
			.speedRatio = 40,
			.topElectricalSpeed = 1000.0,
			.minElectricalSpeed = 50.0
		})
		.CurrentSense()
		.VoltageMode()
		.SinePwm();
}>;

Drive drive;

void Tick() {
	drive.SetPhaseCurrents(0.1f, -0.05f);
	drive.SetCommand(0.2f).Resolve();
}
```

The loop is constant-initialized, so it can be `constinit`. The estimate needs a back EMF, so the module gives no angle at standstill
and at low speed (see Limits). The start from rest is the start source of a [handover](Handover.md), since the module's estimate does not exist there.

## Methods

- `SensorlessSmo(SmoConfig config)`: adds the module with the values of `SmoConfig` below. Each value is checked when the loop is built,
  with the message of the refusal, and the transfer table is built from them. It is an angle source, and it is given once.

`SmoConfig` (all values in SI units except where said; the field order is the order of the struct):

| Field | Unit | Range | Meaning |
|---|---|---|---|
| `sampleRate` | Hz | at least 1 | the rate of the ticks, `Ts = 1 / sampleRate` |
| `voltageBase` | V | positive | `Vb`: the volts that 1.0 per unit of `vd` and `vq` means (the nominal bus) |
| `currentBase` | A | positive | `Ib`: the amperes that 1.0 per unit of the sensed current means |
| `resistance` | ohm | positive | `Rs`, the stator resistance per phase (star value) |
| `inductance` | H | positive | `Ls`, the stator inductance per phase (the observer assumes `Ld = Lq`) |
| `slidingGain` | per unit | positive | `Kslide`, the sliding gain; the sliding term is at most `2 Kslide E0` |
| `filterGain` | per unit | in (0, 1] | `Kslf`, the back EMF filter gain |
| `errorLimit` | per unit | positive | `E0`, the saturation of the current error (the boundary layer's half-width) |
| `fluxLinkage` | Wb | positive | `psi`, the flux linkage, used by `IsConverged` |
| `convergedFraction` | | in (0, 1] | the fraction of the expected back EMF that `IsConverged` needs |
| `speedRatio` | ticks | at least 1 | ticks in a speed period: the speed is measured over it, and the transfer is read at its end |
| `topElectricalSpeed` | turns/s | positive, below `sampleRate / 2` | the top of the transfer table: the speed magnitude it covers |
| `minElectricalSpeed` | turns/s | positive, below the top | the speed floor: `IsConverged` needs the speed estimate at least this |

The builder also refuses:

- a sliding term `2 (2 Kslide E0)^2` above the range of the number type, a gain `Vb / (Ib Ls sampleRate)` above it, and a speed period
  `speedRatio / 2` above it;
- a back EMF coefficient `convergedFraction psi 2 pi sampleRate / Vb` times half the largest `|T|` of the table above the range;
- a filter gain and a sliding gain whose transfer has a pole outside the unit circle (the boundary-layer model is then unstable);
- a reciprocal of the top speed above the range (`1 / (topElectricalSpeed / sampleRate)`, so the top must be at least the number type's
  reciprocal range);
- a number type with a range below 6.3 (the observer's `2 pi` needs it);
- a table whose interpolation fails the sample check (see the table).

## Bases

The loop's voltages are per unit of `Vb`, its currents per unit of `Ib`. With the nominal bus of the drive, `Vb` is the bus voltage and
a command of 1.0 is the bus. The observer's model is in these units; a loop with a different base gives the wrong gains.

## Voltage input

The observer takes the command of the last period: `vd` and `vq` of the loop's state, at the angle of that period. The model holds the
stator voltage over the period, which an inverter does with its duties. The voltage the motor sees depends on the bus:

- With `BusCompensation` the duties are scaled by nominal over measured, so the applied voltage equals the command until a duty clamps.
  The observer's model then holds.
- Without it the applied voltage is the command times measured over nominal. The observer's model holds only when the measured bus
  equals the nominal one (`Vb`); otherwise its voltage is off by that ratio, and the angle error grows with the error of the ratio.

## Equations

The observer, per tick with the stationary voltage `v` of the last period and the current `i` of this tick (per unit, in the observer's
complex form; the header of `SensorlessSmo.h` gives the mapping):

    est(k) = F est(k-1) + G (v(k) - e(k-1) - z(k-1)),    err(k) = est(k) - i(k),
    z(k) = 2 Kslide err(k) (saturated at E0),            e(k) = (1 - Kslf) e(k-1) + Kslf z(k),

with `F = exp(-Rs Ts / Ls)` and `G = Vb / (Ib Rs) (1 - F)`, both computed at build. The observer's angle is the angle of `e`.

The lag. The stator current of the motor over one tick, with the back EMF `E` rotating at the electrical speed `W` and the voltage held,
is `i(k) = F i(k-1) + G (v(k) - c E(k-1))` with `c = Rs (Q - F) / ((Rs + j W Ls)(1 - F))` and `Q = exp(j 2 pi w)`, where `w` is the
electrical turns per tick. In the boundary layer (`|err| < E0`, so `z` is linear in the error) the steady state gives the observer's
transfer from the back EMF to `e`:

    T(Q) = c Kslf Q (2 Kslide) G / den(Q),
    den(Q) = (Q - F)(Q - 1 + Kslf) + G (2 Kslide) ((1 + Kslf) Q - (1 - Kslf)).

The uncompensated angle lags the electrical angle by `-arg T`. The module adds `-arg T / (2 pi)` turns to the observer's angle and wraps
the sum with `Fraction`. The derivation and its check are in the header of `SensorlessSmo.h` and `TestLoopSensorless.cpp`
(`TransferChecks`): the estimator fed the discrete plant with a rotating back EMF agrees with `T` to 1e-14 in double.

Boundary layer. The steady error amplitude is `|err| = |c| |E| G |Q - 1 + Kslf| / |den|`, where `E` is the back EMF in per unit of `Vb`.
The transfer applies while `|err| < E0` on every sample. The condition, in per unit of `Vb`, is

    |E| < E0 |den| / (|c| G |Q - 1 + Kslf|).

Above it the sliding term saturates, the observer is not linear, and the compensation does not apply: that configuration is outside the
model. At 300 rad/s mechanical on the maxon EC 45 flat 251601 set (`Kslf` 0.25, `Kslide` 0.5, `E0` 0.5, 20 kHz) the margin is 4.3.

## The transfer table

`T` depends on the speed and on the gains. The gains are build-time values, so the lag is a table over the speed, built at compile time:

- The table covers the speed magnitude `|w|` from 0 to `topElectricalSpeed / sampleRate` turns per tick, with 128 intervals of width
  `h = top / 128`. For 1000 turns/s at 20 kHz, `h` is 3.9e-4 turn per tick (7.8 turns/s).
- Each entry is the lag `-arg T / (2 pi)` in turns, computed in double at compile time with the constant-expression functions of
  `ConstexprMath`, and rounded once to the number type. The table is 129 entries of 4 bytes, 516 bytes in flash for float and for IQ<24, 64>,
  with four scalars (the top, its reciprocal, the speed floor in turns per tick, and the least `|T|`).
- The period's retune multiplies the speed magnitude by the reciprocal of the top, and then by 128 as two multiplications by powers of
  two. The index is the integer part and the fraction interpolates linearly between two entries, in the number type. The sign of the speed
  is applied to the lag: the lag is odd in the speed, since `T(-w)` is the conjugate of `T(w)`. Zero speed gives zero lag.
- A rate just below the top can round to the interval count itself; its index is then held at the last interval, and the fraction reaches
  one there, so the lag is continuous at the top.
- Above the top the last entry holds: a speed at or above `topElectricalSpeed` takes the entry at the top. Choose the top above the speed the
  drive reaches.

Interpolation bound. Linear interpolation between two entries one step apart errs by at most `h^2 / 8` times the largest `|lag''|` on the
step, with `h` the step (the top speed over the number of intervals). The build takes `sup |lag''|` over the speed range in two parts. The
second derivative of the lag is written in closed form from the transfer: the roots `r1`, `r2` of the denominator `den(Q)` and the pole `F`
of the transfer's `Q - F` factor, and the `atan` of the factor `R + j W Ls` (with `alpha = 2 pi fs Ls / Rs`). It is evaluated at each point
of a grid of 4096 points, and the largest magnitude there is the first part. The second part is half a grid step times a bound on the third
derivative, `|lag'''|`. That bound adds, for each root or pole `a` with `m = |a| < 1`, the third derivative of the phase of `Q - a` on the
unit circle, at most `(2 pi)^3 m (1 + m) / (1 - m)^3`, and for the `atan` term at most `2 alpha^3`; the sum is divided by `2 pi`, because the
lag is the phase over `2 pi`. The bound on the interpolation error is `B = h^2 / 8 sup |lag''|`, and the build requires `B` to be at most
2^-20 turn. The bound is conservative near a root close to the unit circle: the factor `(1 - m)^-3` is large there, while the true third
derivative is smaller. In the reviewer's `FilterGain` configuration, with a root near the circle, the bound is about 2000 times the largest
third derivative, so `B` is above 2^-20 and the build refuses the configuration rather than accepting a larger table error. The build also
checks, at four interior points per step, that the interpolated lag is within `B` of the exact lag: a sample check of the derivation, not the
bound itself. A configuration whose roots are not inside the unit circle is refused (the transfer is then not a stable model).

Values. For the closed-loop test's configuration (1000 turns/s, `Kslf` 0.25, 20 kHz, the maxon set) `sup |lag''|` is 5.3 turns per turn
squared, and `B` is 1.0e-7 turn. For the unit configuration (200 turns/s, 10 kHz, the maxon set, `Kslf` 0.1) `sup |lag''|` is 99.2 and
`B` is 3.0e-7 turn. A finite-difference estimate of the largest `|lag''|` over the unit range is 99.1, within the bound.

The table's accuracy is a stated property of the module: the interpolated lag is within 2^-20 turn of the exact lag, which is 2^-20 x 360 =
3.4e-4 degree of electrical angle. The build requires `B` to be at most this (`tableAccuracy`), and refuses a configuration above it. The
table keeps 128 intervals. With 64 intervals the bound of the unit configuration with `Kslf` 0.1 is 1.2e-6 turn, above the requirement,
so the interval count is not reduced here.

The retune's reciprocal of the top is taken from the top the table stores (in the number type), so that the two multiply to one within the
rounding of the reciprocal alone. It is held as an integer multiplier and shift when the number type's range does not hold the largest
intermediate of the index (the 128 intervals): an `IQ<Q>` with `Q` above 24 has a range 2^(31 - Q), below 128. So the top speed is not limited by the type's range: an
`IQ<28>` builds at 20 kHz with a 1000 turns/s top. Its speed window is limited by the range, not by the top: a window of N ticks is at most
N / 2 turns, which must fit the range, so an `IQ<28>` (range 8) takes at most 16 ticks.

Minimum magnitude. `IsConverged` needs a threshold on `|T|`. The table stores the least `|T|` over the sampled speeds (the grid and four
interior points per step), computed at build, and `IsConverged` uses it. The threshold is conservative only at the sampled speeds: the true
minimum between two samples is not computed. The maximum `|T|` over the same samples is used by the back-EMF Require of the builder.

## Readouts

- `GetEstimatedSpeed()`: the speed of the observer's angle over the last speed period, in electrical turns per period of `speedRatio`
  ticks (as `SpeedLoop::GetSpeed`). It is zero until the first period ends, and after a stop, a start or a halt.
- `GetObserverAngle()`: the uncompensated angle of the last tick, in turns. The loop's angle is the compensated one.
- `IsConverged()`: true when, for `speedRatio` ticks in a row, the held speed estimate is at least `minElectricalSpeed` and the back EMF
  magnitude is at least `convergedFraction psi W / Vb` times the least `|T|` of the table, with `W` the electrical speed of the held
  estimate. It is false at a zero speed, and false whenever the held speed is below the floor, whatever the back EMF.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>()
		.SensorlessSmo(FOC::SmoConfig{
			.sampleRate = 20000.0,
			.voltageBase = 24.0,
			.currentBase = 10.0,
			.resistance = 0.515,
			.inductance = 0.286e-3,
			.slidingGain = 0.5,
			.filterGain = 0.25,
			.errorLimit = 0.5,
			.fluxLinkage = 2.41e-3,
			.convergedFraction = 0.5,
			.speedRatio = 40,
			.topElectricalSpeed = 1000.0,
			.minElectricalSpeed = 50.0
		})
		.CurrentSense()
		.VoltageMode()
		.SinePwm();
}>;

Drive drive;

bool Settle() {
	drive.SetPhaseCurrents(0.1f, -0.05f);
	drive.SetCommand(0.2f).Resolve();
	return drive.IsConverged() && drive.GetObserverAngle() >= 0.0f;
}
```

The gains are build-time values, not run-time setters: the table depends on them. A loop that must change its gains at run time needs a
module that builds the table again; that option is not built.

## The closed-loop start

[Handover](Handover.md#the-closed-loop-start) runs the observer in a start on the plant (`TestClosedSensorlessStart.cpp`), without
decoupling. Decoupling takes the per-tick difference of the loop's angle; with a sensorless source that is the observer's angle, and
its per-tick error enters the decoupling voltage. Bounding that error through the speed loop's closed-loop gain (the speed error from the
angle error, and back into the observer's compensation) gives a loop gain of about 2.1 to 2.4, so the bound has no fixed point. The
A decoupling taken from the observer's held speed, and a closed-loop bound for the start, are not derived; both are open.

After the join, the observer's angle is checked every tick against the formula
`B0 + S (|held - w| + R)` evaluated on the plant's own speed: `B0` is the table's interpolation bound plus the plant's integration term and
the number type's term, `S` is the supremum of the lag's slope over the speed range, `held` is the speed the loop holds, `w` the plant's
electrical speed, and `R` the range of the plant's speed over the last speed window. This is a per-tick invariant of the trajectory the loop
produced, not a derived bound on the closed loop: the observer's own transient under a speed change, beyond the window range `R`, is not
covered, and the closed loop's stability is not shown. The largest ratio of error to this formula is 0.92, at the first running tick, where
the speed loop takes its first steps: that is not a margin on the closed loop.

In the steady windows before the load step and after its return, the speed is within the model's settled error (the model's deviation from
the reference, and its speed bound for the neglected terms), and the angle is within the per-tick invariant over the window. The
constant-speed form `B0 + S |held - w|` does not apply there: the speed loop's steps within a speed window are above `B0 / S`.

## Limits

- Standstill and low speed. The back EMF is proportional to the speed, so the estimate is noise below some speed. The closed-loop test
  runs at 300 rad/s mechanical. `IsConverged` is false below `minElectricalSpeed`, so a noisy estimate at rest does not read as converged.
  The start from rest needs the start source of a [handover](Handover.md).
- Boundary layer. The transfer and the compensation are the linear model's, valid while `|err| < E0`.
- Speed above the top. The table holds its last entry above `topElectricalSpeed`, so the compensation is then the top's, not the
  transfer's at the true speed. Choose the top above the drive's speed.
- Refused with the module: `Position`, `ZeroOffset` and `Alignment` need `AbsoluteSensor` or `ResolverAngle` (the messages name them);
  `CurrentSense` is needed (`FOC: SensorlessSmo needs CurrentSense`).
- A start from an open-loop angle, and the handover between the two, is a separate module, which is not built. Until it is, a loop with
  this module starts from an angle the module does not provide.

## Cost

The size rows are in the table of the [FOC page](../../README.md#blocks-from-simple-to-complex): the space vector current loop with
the module in float and IQ<24, 64>, against the same loop with `AbsoluteSensor`. Each row is the loop minus the baseline, in bytes at
`-Os`; the M4 rows are hard float.

| Loop | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| SensorlessSmo, float | 3252 | 248 | 8552 | 248 |
| AbsoluteSensor, float (the same chain) | 1328 | 136 | 6224 | 136 |
| SensorlessSmo, IQ<24, 64> | 4428 | 248 | 4624 | 248 |
| AbsoluteSensor, IQ<24, 64> (the same chain) | 1664 | 136 | 2008 | 136 |

The module against the absolute sensor is 1924 bytes of M4 text and 2328 of M0+ text in float, and 2760 and 2616 in IQ<24, 64>; RAM is
112 bytes more (248 against 136), the estimator's data.

The composition of the float M4 row, from its symbols (`arm-none-eabi-nm` of the size image): the table and the loop's constant
configuration (`FOC::Loop<...>::config`, 572 bytes); `SensorlessEstimator<float>::Resolve` (696 bytes: the observer step, the retune
and `IsConverged`); the observer's `atan2` (`TrigDetail::Atan2Float`, 300 bytes); `InversePark` (80 bytes) with `TurnTrig::Sin` (44 bytes)
and the trigonometry it shares (`TrigDetail::SineAtQuadrant`, `ReduceHalfPi`, `ArctanSmall`, `ArctanUnit`, `CosFloat`). The loop object is
248 bytes of RAM (`loop`, 0xf8). The run-time work of the retune is a multiplication, a comparison, an integer conversion and two
interpolations of the number type per speed period; there is no library call.
