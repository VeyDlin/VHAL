# SensorlessSmo

The electrical angle of a PMSM without a position sensor, from a sliding mode current observer. The observer estimates the back EMF
from the stator voltage and the two-phase current, and its angle is the angle of the back EMF. The observer's angle lags the electrical
angle by a phase that depends on the speed; the module removes that lag with the observer's whole transfer, read from a table at each
speed period. The module is the angle source of a loop, so a loop has one of `AbsoluteSensor`, `ResolverAngle`, `OpenLoop` or
`SensorlessSmo`. It needs `CurrentSense`. Header: `Common/Utilities/Math/FOC/Modules/Angle/SensorlessSmo.h`.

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
			.speedRatio = 40,
			.topElectricalSpeed = 1000.0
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

The loop is constant-initialized, so it can be `constinit`. The estimate needs a back EMF, so the module gives no angle at standstill and
at low speed (see Limits). A start needs a handover from an open loop; that is a later stage and is not in this module.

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
| `filterGain` | per unit | in (0, 1] | `Kslf`, the back EMF filter gain (its corner is about `Kslf sampleRate / (2 pi)`) |
| `errorLimit` | per unit | positive | `E0`, the saturation of the current error (the boundary layer's half-width) |
| `fluxLinkage` | Wb | positive | `psi`, the flux linkage, used by `IsConverged` |
| `convergedFraction` | | in (0, 1] | the fraction of the expected back EMF that `IsConverged` needs |
| `speedRatio` | ticks | at least 1 | ticks in a speed period: the speed is measured over it, and the transfer is read at its end |
| `topElectricalSpeed` | turns/s | positive, below `sampleRate / 2` | the top of the transfer table: the speed magnitude it covers |

The builder also refuses a sliding term `2 (2 Kslide E0)^2` above the range of the number type, a gain `Vb / (Ib Ls sampleRate)`
above it, a speed period `speedRatio / 2` above it, and a back EMF coefficient `convergedFraction psi 2 pi sampleRate / Vb` (half of it) above
it. A number type with a range below 6.3 is refused (the observer's `2 pi` needs it). A transfer table whose midpoints are outside its
interpolation bound is refused too (see the table).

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

with `F = exp(-Rs Ts / Ls)` and `G = Vb / (Ib Rs) (1 - F)`, both computed at build. The observer's angle is the angle of `e`.

The lag. The stator current of the motor over one tick, with the back EMF `E` rotating at the electrical speed `W` and the voltage held,
is `i(k) = F i(k-1) + G (v(k) - c E(k-1))` with `c = Rs (Q - F) / ((Rs + j W Ls)(1 - F))` and `Q = exp(j 2 pi w)`, where `w` is the
electrical turns per tick. In the boundary layer (`|err| < E0`, so `z` is linear in the error) the steady state gives the observer's
transfer from the back EMF to `e`:

    T(Q) = c Kslf Q (2 Kslide) G / ((Q - F)(Q - 1 + Kslf) + G (2 Kslide) ((1 + Kslf) Q - (1 - Kslf))).

The uncompensated angle lags the electrical angle by `-arg T`. The module adds `-arg T / (2 pi)` turns to the observer's angle and
wraps the sum with `Fraction`. The derivation and its check are in the header of `SensorlessSmo.h` and `TestLoopSensorless.cpp`
(`TransferChecks`): the estimator fed the discrete plant with a rotating back EMF agrees with `T` to 1e-14 in double.

Boundary layer. The steady error amplitude is `|err| = |c| |E| G |Q - 1 + Kslf| / |den|`, where `den` is the denominator of `T` and `E`
the back EMF in per unit of `Vb`. The transfer applies while `|err| < E0` on every sample. The condition, in per unit of `Vb`, is

    |E| < E0 |den| / (|c| G |Q - 1 + Kslf|).

Above it the sliding term saturates, the observer is not linear, and the compensation does not apply: that configuration is outside the
model. At 300 rad/s mechanical on the maxon EC 45 flat 251601 set (`Kslf` 0.25, `Kslide` 0.5, `E0` 0.5, 20 kHz) the margin is 4.3.

## The transfer table

`T` depends on the speed and on the gains. The gains are build-time values, so `T` is a table over the speed, built at compile time:

- The table covers the speed magnitude `|w|` from 0 to `topElectricalSpeed / sampleRate` turns per tick. It has 64 intervals, so the step
  is `top / 64` turns per tick; for `topElectricalSpeed` 1000 turns/s at 20 kHz, the step is 7.8e-4 turn per tick (15.6 turns/s).
- Each entry is the lag `-arg T / (2 pi)` (turns) and the magnitude `|T|`, computed in double at compile time with the constant-expression
  functions of `ConstexprMath` and rounded once to the number type. The table is 2 x 65 entries of 4 bytes (520 bytes for float and for
  IQ<24, 64>), a constant of the loop, in flash.
- The period's retune is an index `floor(|w| / top * 64)`, a linear interpolation between two entries in the number type, and the sign of
  the speed for the lag. The lag is odd in the speed (`T(-w)` is the conjugate of `T(w)`), and the magnitude is even. Zero speed gives
  zero lag.
- Above the top the last entry holds: a speed at or above `topElectricalSpeed` takes the entry at the top. Choose the top above the speed
  the drive reaches; the table is then the transfer at every speed of the drive.

Interpolation bound. The linear interpolation between two entries a cell apart errs by at most `h^2 / 8` times the largest `|phase''|`
on the cell (`h` the step). The bound used is `B = max|D_i| / 4`, a quarter of the largest second difference of the exact table: `D_i` is
`h^2 phase''` at some point of the cell pair, so `|D_i| / 4` is the estimate of `h^2 / 8 max|phase''|` with a factor of two for the
higher-order terms. The build checks the estimate at the midpoint of every cell: the interpolated value there differs from the exact
transfer by at most `B`, for the lag and for the magnitude. If a midpoint fails, the configuration does not compile.

For the maxon configuration of the closed-loop test (1000 turns/s, `Kslf` 0.25, 20 kHz) the bounds are `B` lag 6.0e-7 turn and magnitude
7.8e-6. For the unit configuration (200 turns/s, 10 kHz, `Kslf` 0.1) they are 2.29e-5 turn and 5.9e-5.

## Readouts

- `GetEstimatedSpeed()`: the speed of the observer's angle over the last speed period, in electrical turns per period of `speedRatio`
  ticks (as `SpeedLoop::GetSpeed`). It is zero until the first period ends, and after a stop, a start or a halt.
- `GetObserverAngle()`: the uncompensated angle of the last tick, in turns. The loop's angle is the compensated one.
- `IsConverged()`: true when the back EMF magnitude is at least `convergedFraction psi W` times `|T|` (per unit of `Vb`, `|T|` from the
  table at the speed), for `speedRatio` ticks in a row. It is false at a zero speed.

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
			.speedRatio = 40,
			.topElectricalSpeed = 1000.0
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

The gains are not run-time setters: the table depends on them, so `Kslide` and `Kslf` are set by `SmoConfig` at build. A loop whose gains
must change at run time needs the table built again, which is an option of the module that is not built yet (tracked as an issue).

## Limits

- Standstill and low speed. The back EMF is proportional to the speed, so the estimate is noise below some speed. The closed-loop test
  runs at 300 rad/s mechanical. `IsConverged` is false at a zero speed, but a low-speed estimate can meet the expected magnitude by noise.
  The loop needs a start from another angle source.
- Boundary layer. See above: the transfer and the compensation are the linear model's, valid while `|err| < E0`.
- Speed above the top. The table holds its last entry above `topElectricalSpeed`, so the compensation is then the top's, not the
  transfer's at the true speed. Choose the top above the drive's speed.
- Refused with it: `Position`, `ZeroOffset` and `Alignment` need `AbsoluteSensor` or `ResolverAngle` (the messages name them);
  `CurrentSense` is needed (`FOC: SensorlessSmo needs CurrentSense`).
- Not in this module: a handover from an open loop (a later stage).

## Cost

The size rows are in the table of the [FOC page](../../README.md#blocks-from-simple-to-complex): the space vector current loop with
the module in float and IQ<24, 64>, against the same loop with `AbsoluteSensor`. Each row is the loop minus the baseline, in bytes at
`-Os`; the M4 rows are hard float.

| Loop | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| SensorlessSmo, float | 3248 | 248 | 8576 | 248 |
| SensorlessSmo, float, without the retune (the code of the per-period compensation removed) | 2496 | 248 | 7780 | 248 |
| AbsoluteSensor, float (the same chain) | 1328 | 136 | 6224 | 136 |
| SensorlessSmo, IQ<24, 64> | 4484 | 248 | 4680 | 248 |
| SensorlessSmo, IQ<24, 64>, without the retune | 3732 | 248 | 3964 | 248 |
| AbsoluteSensor, IQ<24, 64> (the same chain) | 1664 | 136 | 2008 | 136 |

The module against the absolute sensor: float 1920 bytes of M4 text (the table 520, the retune 752, the observer and the rest 648),
float 2352 bytes of M0+ text; IQ<24, 64> 2820 bytes of M4 text and 2672 of M0+ text. RAM: 248 bytes, against 136 for the absolute sensor, so
112 bytes more: the estimator's data (116 bytes, the observer, the speed measure and the state). The RAM of the library's reentrancy
state that an earlier version pulled in (392 bytes, through the run-time `expm1f`) is gone, because the observer's constants are built at
compile time.

The compensation's own cost is the table (520 bytes in flash, one per loop) and the retune code (752 bytes of M4 text in float and IQ,
796 of M0+ float, 716 of M0+ IQ24). Its run-time cost is one comparison, one division, one multiplication, one index and two
interpolations of the number type per speed period, and no library call.
