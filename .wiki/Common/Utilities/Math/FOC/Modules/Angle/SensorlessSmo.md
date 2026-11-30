# SensorlessSmo

The electrical angle of a PMSM without a position sensor, from a sliding mode current observer. The observer estimates the back EMF
from the stator voltage and the two-phase current, and its angle is the angle of the back EMF. The observer's angle lags the electrical
angle by a phase that depends on the speed; the module removes that lag with the observer's whole transfer, computed once per speed
period. The module is the angle source of a loop, so a loop has one of `AbsoluteSensor`, `ResolverAngle`, `OpenLoop` or `SensorlessSmo`.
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
			.slidingGain = 1.0,
			.filterGain = 0.25,
			.errorLimit = 0.5,
			.fluxLinkage = 2.41e-3,
			.convergedFraction = 0.5,
			.speedRatio = 40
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

Not in a loop: the start. The estimate needs a back EMF, so the module gives no angle at standstill and at low speed (see Limits). A
start needs a handover from an open loop; that is a later stage and is not in this module.

## Methods

- `SensorlessSmo(SmoConfig config)`: adds the module with the values of `SmoConfig` below. Each value is checked when the loop is built,
  with the message of the refusal. It is an angle source, and it is given once.

`SmoConfig` (all values in SI units except where said; the field order is the order of the struct):

| Field | Unit | Range | Meaning |
|---|---|---|---|
| `sampleRate` | Hz | at least 1 | the rate of the ticks, `Ts = 1 / sampleRate` |
| `voltageBase` | V | positive | `Vb`: the volts that 1.0 per unit of `vd` and `vq` means (the nominal bus) |
| `currentBase` | A | positive | `Ib`: the amperes that 1.0 per unit of the sensed current means |
| `resistance` | ohm | positive | `Rs`, the stator resistance per phase (star value) |
| `inductance` | H | positive | `Ls`, the stator inductance per phase (the observer assumes `Ld = Lq`) |
| `slidingGain` | per unit | positive | `Kslide`, the sliding gain; the sliding term is at most `2 Kslide E0` |
| `filterGain` | per unit | in (0, 1] | `Kslf`, the back EMF filter gain (its corner is about `Kslf sampleRate / (2 pi)`) |
| `errorLimit` | per unit | positive | `E0`, the saturation of the current error (the boundary layer's half-width) |
| `fluxLinkage` | Wb | positive | `psi`, the flux linkage, used by `IsConverged` |
| `convergedFraction` | | in (0, 1] | the fraction of the expected back EMF that `IsConverged` needs |
| `speedRatio` | ticks | at least 1 | ticks in a speed period: the speed is measured over it, and the transfer is retuned at its end |

The builder also refuses a sliding term `2 (2 Kslide E0)^2` above the range of the number type, a gain `Vb / (Ib Ls sampleRate)`
above it, a speed period `speedRatio / 2` above it, and a back EMF coefficient `convergedFraction psi 2 pi sampleRate / Vb` (half of it) above
it. A number type with a range below 6.3 is refused (the observer's `2 pi` needs it).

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
complex form, see the header of `SensorlessSmo.h` for the mapping):

    est(k) = F est(k-1) + G (v(k) - e(k-1) - z(k-1)),    err(k) = est(k) - i(k),
    z(k) = 2 Kslide err(k) (saturated at E0),            e(k) = (1 - Kslf) e(k-1) + Kslf z(k),

with `F = exp(-Rs Ts / Ls)` and `G = Vb / (Ib Rs) (1 - F)`. The observer's angle is the angle of `e`.

The lag. The stator current of the motor over one tick, with the back EMF `E` rotating at the electrical speed `W` and the voltage held,
is `i(k) = F i(k-1) + G (v(k) - c E(k-1))` with `c = Rs (Q - F) / ((Rs + j W Ls)(1 - F))` and `Q = exp(j 2 pi w)`, where `w` is the
electrical turns per tick. In the boundary layer (`|err| < E0`, so `z` is linear in the error) the steady state gives the observer's
transfer from the back EMF to `e`:

    T(Q) = c Kslf Q (2 Kslide) G / ((Q - F)(Q - 1 + Kslf) + G (2 Kslide) ((1 + Kslf) Q - (1 - Kslf))).

The uncompensated angle lags the electrical angle by `-arg T`. The module adds `-arg T / (2 pi)` turns to the observer's angle and
wraps the sum with `Fraction`. `T` depends on the speed only, so it is computed once per speed period, from the speed of the period that
has ended. The cost of that computation is two complex products and two complex quotients, one `atan2`, one square root, one sine and one
cosine, once per `speedRatio` ticks; the per-tick cost is one addition and one `Fraction` for the angle. Changing `Kslide` or `Kslf` with a
setter takes effect in the transfer at the next speed period.

At a zero speed the transfer is real, `c D G / ((1 - F) + 2 G D)` with `D = 2 Kslide`, which tends to one half for a large `Kslide`: the
observer's back EMF is then half the true one. A real gain does not change the angle; it is in `|T|`, which `IsConverged` uses.

The check is in `TestLoopSensorless.cpp` (`TransferChecks`): the estimator fed the discrete plant with a rotating back EMF agrees with `T`
to 1e-14 in double, and the lag it stores is the phase of `T`.

Boundary layer. The steady error amplitude is `|err| = |c| |E| G |Q - 1 + Kslf| / |den|`, where `den` is the denominator of `T` and `E`
the back EMF in per unit of `Vb`. The transfer applies while `|err| < E0` on every sample. The condition, in per unit of `Vb`, is

    |E| < E0 |den| / (|c| G |Q - 1 + Kslf|).

Above it the sliding term saturates, the observer is not linear, and the compensation does not apply: that configuration is outside the
model. At 300 rad/s mechanical on the maxon EC 45 flat 251601 set (`Kslf` 0.25, `Kslide` 0.5, `E0` 0.5, 20 kHz) the margin is 4.3.

## Readouts and setters

- `GetEstimatedSpeed()`: the speed of the observer's angle over the last speed period, in electrical turns per period of `speedRatio`
  ticks (as `SpeedLoop::GetSpeed`). It is zero until the first period ends, and after a stop, a start or a halt.
- `GetObserverAngle()`: the uncompensated angle of the last tick, in turns. The loop's angle is the compensated one.
- `IsConverged()`: true when the back EMF magnitude is at least `convergedFraction psi W` times `|T|` (per unit of `Vb`), for
  `speedRatio` ticks in a row. It is false at a zero speed.
- `SetSlidingGain(F value)`: the sliding gain `Kslide`. A NaN, an infinity or a value that is not positive is `invalidParameter`; a value
  whose sliding term leaves the range of the number type is `outOfRange`. A refused value keeps the previous gain.
- `SetFilterGain(F value)`: the filter gain `Kslf`, in (0, 1]. A value outside it, and NaN, is `invalidParameter`; the previous gain is
  kept.

A double value is taken by the setters of a float loop only (an IQ loop takes a float), as the other setters.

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
			.slidingGain = 1.0,
			.filterGain = 0.25,
			.errorLimit = 0.5,
			.fluxLinkage = 2.41e-3,
			.convergedFraction = 0.5,
			.speedRatio = 40
		})
		.CurrentSense()
		.VoltageMode()
		.SinePwm();
}>;

Drive drive;

bool Settle() {
	drive.SetFilterGain(0.2f);
	drive.SetSlidingGain(1.2f);
	drive.SetPhaseCurrents(0.1f, -0.05f);
	drive.SetCommand(0.2f).Resolve();
	return drive.IsConverged();
}
```

## Limits

- Standstill and low speed. The back EMF is proportional to the speed, so the estimate is noise below some speed; the checks of the
  closed-loop test runs at 300 rad/s mechanical. `IsConverged` is false at a zero speed, but a low-speed estimate can meet the
  expected magnitude by noise. The loop needs a start from another angle source.
- Boundary layer. See above: the transfer and the compensation are the linear model's, valid while `|err| < E0`.
- Start-up code. The observer's constants are computed when the loop is built, with `exp` and `expm1`, so a loop with this module is not
  `constinit` (the other modules are).
- Refused with it: `Position`, `ZeroOffset` and `Alignment` need `AbsoluteSensor` or `ResolverAngle` (the messages name them); `CurrentSense`
  is needed (`FOC: SensorlessSmo needs CurrentSense`).
- Not in this module: a handover from an open loop (a later stage).

## Cost

The size rows are in the table of the [FOC page](../../README.md#blocks-from-simple-to-complex): the loop with the module in float and IQ<24, 64>
(a space vector current loop) against the same loop with `AbsoluteSensor`. The compensation's own cost is the difference between the loop with the
per-period retune and the loop without it, measured by removing the retune call (not a shipped configuration):

| Loop | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| SensorlessSmo, float, with the compensation | 3848 | 664 | 9688 | 664 |
| SensorlessSmo, float, without the compensation | 2876 | 272 | 8172 | 272 |
| AbsoluteSensor, float (the same chain) | 1328 | 136 | 6224 | 136 |
| SensorlessSmo, IQ<24, 64>, with the compensation | 6144 | 664 | 11844 | 664 |
| SensorlessSmo, IQ<24, 64>, without the compensation | 4176 | 272 | 7060 | 272 |
| AbsoluteSensor, IQ<24, 64> (the same chain) | 1664 | 136 | 2008 | 136 |

The module against the absolute sensor costs 2520 bytes of M4 text in float and 4480 in IQ<24, 64>, and 528 bytes of RAM. The RAM is the
estimator's 136 bytes, and 392 bytes more that the per-period retune adds (the cause of those 392 bytes was not isolated). The compensation
alone costs 972 bytes of M4 text in float and 1968 in IQ<24, 64>. The observer's constants (`expm1` and `exp` at run time) and the observer
are the rest of the text. The loop with this module is not `constinit`, so it needs start-up code.
