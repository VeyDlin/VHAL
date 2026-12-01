# Cogging

`Compensation::Cogging`: an anti-cogging table over one turn of the shaft, read by linear interpolation, with an optional learning mode. The controller adds the table's torque to its output, so the cogging torque of the motor, which is periodic in the mechanical angle, is cancelled without a model of the motor.

```cpp
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


using Cogging = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(12).Table();
}>;


float Torque(const Cogging& cogging, float angleTurns) {
	return cogging.Torque(angleTurns);
}
```

The configuration is a captureless lambda that returns a `CoggingBuilder`. The number type is `float`, `double` or `IQ<Q>`. The example above is the float form; the IQ form is in the section below.

## The table

The table has `N` points over one turn. Entry `k` is the torque at the angle `k / N` turns, in N m. `Torque(angle)` wraps the angle to one turn, finds the two points around it, and returns the value on the straight line between them:

    turn     = angle - floor(angle)
    position = turn N
    k        = floor(position), with T[N] = T[0]
    tau_c    = T[k] (1 - (position - k)) + T[k + 1] (position - k)

At a point the value is the point itself, and the value is continuous across the turn, since the last segment ends at the first point. The interpolation is the straight line, with no source formula: it is the plain linear interpolation of the table. It is written as a convex combination of the two points, so its value lies between them.

## Learning

The learning mode fills the table while the shaft runs at a constant speed. The torque that holds the speed is the cogging torque plus a constant. Each visit of a cell moves the cell toward the measured torque by the gain `g`, the fraction of the error that one visit removes:

    T[k] = T[k] + g (measured - T[k]),   k = the cell nearest to the angle

After a run, `StopLearning` removes the mean of the table over the turn, so the table holds the periodic part only. The rule is the block's own exponential update. No formula of another source is used. After `M` visits of a cell with a constant target, the error of the cell is `(1 - g)^M` times its first error, which is the convergence the tests check.

## Configuration

Each module is a builder call. A module that is not called is absent from the object and from the image.

| Call | Meaning | Unit |
|---|---|---|
| `Points(count)` | The number of points over one turn. Three or more, and below the largest value of the number type (2048 for `IQ<20>`) | count |
| `Table()` | The table of points, set by `SetPoint`. Required | |
| `Learning(gain, speed)` | The learning mode: the gain of one visit, `0 < gain <= 1`, and the run speed. The arguments are `double` constants | fraction; turns/s |

The rules are checked on the finished builder: a compensation needs a `Table`, `Points` must be at least 3, the learning gain must be in `(0, 1]`, and for an IQ table the run speed must fit the number type. Each message names this class.

The largest configuration has 64 points and the learning mode:

```cpp
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


using CoggingLearn = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>()
		.Points(64)
		.Table()
		.Learning(0.1, 0.5);
}>;
```

## IQ form

An IQ table holds torques up to `2^(31 - Q)` N m: `IQ<20>` holds magnitudes up to 2048 N m, and its resolution is `2^-20` N m. The configuration is the same, with the IQ type in place of `float`:

```cpp
#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/IQMath/IQ.h>


using CoggingIq = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<IQ<20>>()
		.Points(64)
		.Table()
		.Learning(0.1, 0.5);
}>;


IQ<20> Torque(const CoggingIq& cogging, IQ<20> angleTurns) {
	return cogging.Torque(angleTurns);
}
```

The IQ form takes IQ angles and torques. Its refusals keep the table, so no value saturates silently:

- `SetPoint` refuses a value that does not fit with `outOfRange`. A value of 2048 N m or more does not fit `IQ<20>`.
- `Learn` refuses a visit whose difference from the cell does not fit with `outOfRange`, and the cell keeps its value.
- `StopLearning` refuses a mean removal whose result does not fit with `outOfRange`. The table keeps its values, and the learning goes on, so a later `StopLearning` can succeed after the table is changed.

The mean of an IQ table is taken on the raw values in 64 bits, so the sum cannot overflow. The interpolation is a convex combination, so it stays in range without a check.

## Methods

| Method | Returns | Meaning |
|---|---|---|
| `Torque(angleTurns)` | `Real` | The torque to feed forward, N m, at an angle in turns (wrapped to one turn); a NaN or infinite angle gives zero |
| `SetPoint(index, value)` | `ResultStatus` | Sets point `index` to `value`, N m. An index of `Points` or more is `invalidParameter`, a NaN is `invalidParameter`, and a value that does not fit the number type (an infinite value included) is `outOfRange`; the old value stays |
| `StartLearning()` | `ResultStatus` | Starts the learning mode. Declared with `Learning` only |
| `Learn(angleTurns, measuredTorque)` | `ResultStatus` | One visit of the learning run. `notReady` when the learning is not running; a NaN measurement, or a NaN or infinite angle, is `invalidParameter`; a value, or a difference from the cell, that does not fit is `outOfRange`, and the cell keeps its value. Declared with `Learning` only |
| `StopLearning()` | `ResultStatus` | Stops the learning and removes the mean over the turn. `notReady` when the learning is not running; a result that does not fit is `outOfRange`, the table keeps its values and the learning goes on. Declared with `Learning` only |
| `RunSpeed()` | `Real` | The run speed of the learning, turns per second. Declared with `Learning` only |

## Use

The table is filled by a learning run, at a constant speed, and then the compensation is used in the loop:

```cpp
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


using CoggingLearn = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>()
		.Points(64)
		.Table()
		.Learning(0.1, 0.5);
}>;


void LearnRun(CoggingLearn& cogging, const float* angles, const float* torques, int count) {
	cogging.StartLearning();

	for (int i = 0; i < count; i++) {
		cogging.Learn(angles[i], torques[i]);
	}

	cogging.StopLearning();
}


float Command(const CoggingLearn& cogging, float angleTurns, float pidOutput) {
	return pidOutput + cogging.Torque(angleTurns);
}
```

The learning run's speed is `RunSpeed()`, turns per second; the caller holds the shaft at that speed while it learns.

## Checks

The host tests (`Compensation` label) check the interpolation on a line with a known slope, the wrap of the angle, the refusals of `SetPoint`, and the learning on a declared profile, for `float`, `double` and `IQ<20>`. The profile is a harmonic test input, `0.2 N m sin(2 pi 3 k / 4)` plus a constant offset of 0.7 N m. It is not the cogging torque of any motor, and no motor set in the repository claims a cogging figure. The learned table after the mean removal is within `2e-6` N m of the profile for `double`, a bound of `2 * 0.9 * 0.5^20`, the error of 20 visits at gain 0.5. For `IQ<20>` the bound is `1e-5` N m, about ten `2^-20` N m steps: the transient of 20 visits, the steady error of a rounded update at gain 0.5 (at most two steps), and the mean removal.

The closed loop test (`TestCoggingLoop`) runs a rotor with the table set point by point to a declared four-cycles-per-turn profile. Each tick the profile is subtracted from the drive torque and the table is read at the rotor's angle, and the speed ripple of the loop stays within the bound derived in the test, 1e-3 N m of the interpolation error.

## Context

`Torque` is the read of the tick, and `Learn`, `StartLearning` and `StopLearning` change the table that `Torque` reads at two neighbouring entries. The block does not lock. `StopLearning` writes every entry in a loop, so a tick between two of those writes reads a table that is partly shifted by the mean. The caller runs the learning calls in the tick's context, or holds the tick while `StopLearning` runs.

## Size

The sizes are measured by `SizeProfiles.cmake` at `-Os`, each row the image of the probe minus the image of an entry with no block. The probe is a `static` block that sets one point, so the table is in the image's data; the RAM column is the table and the learning state.

| Configuration | Cortex-M4, hard float (text, RAM) | Cortex-M4, soft float (text, RAM) | Cortex-M0+ (text, RAM) |
|---|---|---|---|
| `float`: `Points(12).Table()` | 368, 48 | 852, 48 | 2500, 48 |
| `float`: `Points(64).Table().Learning(0.1, 0.5)` | 596, 260 | 1120, 260 | 2780, 260 |
| `IQ<20>`: `Points(12).Table()` | 452, 48 | 884, 48 | 2616, 48 |
| `IQ<20>`: `Points(64).Table().Learning(0.1, 0.5)` | 656, 260 | 1076, 260 | 2860, 260 |

The RAM is 4 bytes per point (the table) and 4 bytes of learning state. The learning code is in the image only when the module is declared: the float learning row is 228 bytes of hard-float text above the table row, and the IQ learning row is 204 bytes above its table row on Cortex-M4. On Cortex-M4 with soft float the float learning row is 268 bytes above its table row and the IQ learning row is 192 bytes above its table row.
