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

The configuration is a captureless lambda that returns a `CoggingBuilder`. The number type is `float` or `double`.

## The table

The table has `N` points over one turn. Entry `k` is the torque at the angle `k / N` turns, in N m. `Torque(angle)` wraps the angle to one turn, finds the two points around it, and returns the value on the straight line between them:

    turn     = angle - floor(angle)
    position = turn N
    tau_c    = T[k] + (position - k) (T[k + 1] - T[k]),   k = floor(position), with T[N] = T[0]

At a point the value is the point itself, and the value is continuous across the turn, since the last segment ends at the first point. The interpolation is the straight line, with no source formula: it is the plain linear interpolation of the table.

## Learning

The learning mode fills the table while the shaft runs at a constant speed. The torque that holds the speed is the cogging torque plus a constant. Each visit of a cell moves the cell toward the measured torque by the gain `g`, the fraction of the error that one visit removes:

    T[k] = T[k] + g (measured - T[k]),   k = the cell nearest to the angle

After a run, `StopLearning` removes the mean of the table over the turn, so the table holds the periodic part only. The rule is the block's own exponential update. No formula of another source is used. After `M` visits of a cell with a constant target, the error of the cell is `(1 - g)^M` times its first error, which is the convergence the tests check.

## Configuration

Each module is a builder call. A module that is not called is absent from the object and from the image.

| Call | Meaning | Unit |
|---|---|---|
| `Points(count)` | The number of points over one turn. Three or more | count |
| `Table()` | The table of points, set by `SetPoint`. Required | |
| `Learning(gain, speed)` | The learning mode: the gain of one visit, `0 < gain <= 1`, and the run speed | fraction; turns/s |

The rules are checked on the finished builder: a compensation needs a `Table`, `Points` must be at least 3, and the learning gain must be in `(0, 1]`. Each message names this class.

The largest configuration has 64 points and the learning mode:

```cpp
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


using CoggingLearn = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>()
		.Points(64)
		.Table()
		.Learning(0.1f, 0.5f);
}>;
```

## Methods

| Method | Returns | Meaning |
|---|---|---|
| `Torque(angleTurns)` | `float` | The torque to feed forward, N m, at an angle in turns (wrapped to one turn) |
| `SetPoint(index, value)` | `ResultStatus` | Sets point `index` to `value`, N m. An index of `Points` or more is `invalidParameter`, a NaN is `invalidParameter`, an infinite value is `outOfRange`; the old value stays |
| `StartLearning()` | `ResultStatus` | Starts the learning mode. Declared with `Learning` only |
| `Learn(angleTurns, measuredTorque)` | `ResultStatus` | One visit of the learning run. `notReady` when the learning is not running; a NaN is `invalidParameter`, an infinite value `outOfRange`. Declared with `Learning` only |
| `StopLearning()` | `ResultStatus` | Stops the learning and removes the mean over the turn. `notReady` when the learning is not running. Declared with `Learning` only |
| `RunSpeed()` | `float` | The run speed of the learning, turns per second. Declared with `Learning` only |

## Use

The table is filled by a learning run, at a constant speed, and then the compensation is used in the loop:

```cpp
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


using CoggingLearn = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>()
		.Points(64)
		.Table()
		.Learning(0.1f, 0.5f);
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

The host tests (`Compensation` label) check the interpolation on a line with a known slope, the wrap of the angle, the refusals of `SetPoint`, and the learning on a declared profile. The profile is a harmonic test input, `0.2 N m sin(2 pi 3 k / 4)` plus a constant offset of 0.7 N m. It is not the cogging torque of any motor, and no motor set in the repository claims a cogging figure. The learned table after the mean removal is within `2e-6` N m of the profile, a bound of `2 * 0.9 * 0.5^20`, the error of 20 visits at gain 0.5.

## Size

The sizes are measured by `SizeProfiles.cmake` at `-Os`, each row the image of the probe minus the image of an entry with no block. The probe is a `static` block that sets one point, so the table is in the image's data; the RAM column is the table and the learning state.

| Configuration | Cortex-M4, hard float (text, RAM) | Cortex-M4, soft float (text, RAM) | Cortex-M0+ (text, RAM) |
|---|---|---|---|
| `Points(12).Table()` | 288, 48 | 776, 48 | 2428, 48 |
| `Points(64).Table().Learning(0.1f, 0.5f)` | 412, 260 | 908, 260 | 2552, 260 |

The RAM is 4 bytes per point (the table) and 4 bytes of learning state. The largest row is 124 bytes of hard-float text above the smallest, which holds the learning code and the larger point count. A table with no learning has no learning code.
