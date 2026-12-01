# StepFitter

A least-squares fit of a first-order plus dead time model to a recorded step response, as a non-blocking stepper. The record is collected one sample per tick, then the search over a grid of time constants and dead times takes one cell per tick. The best cell gives the gain, the time constant and the dead time. The model goes to the rules of [Rule](Rule.md), as the two-point identification does in [StepTwoPoint](StepTwoPoint.md).

```cpp
#include <Utilities/Math/Tuning/Model/StepFitter.h>
```

## Configuration

The configuration is a captureless lambda that returns a `StepFitterBuilder`. Each call of the builder is given once.

Smallest:

```cpp
#include <Utilities/Math/Tuning/Model/StepFitter.h>

using Fit = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Samples(200)
		.Grid(16, 16);
}>;
```

Turns on: a unit step, a record of 200 samples, a grid of 16 time constants by 16 dead times, with no noise filter, and a sample rate of 1000 Hz.

Largest:

```cpp
#include <Utilities/Math/Tuning/Model/StepFitter.h>

using FitFiltered = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Filter(20.0f)
		.Samples(200)
		.Grid(16, 16);
}>;
```

Turns on: a noise filter at 20 Hz in front of the record, and in the model, so the filter's lag is not read as dead time. The sample rate is 1000 Hz.

| Call | Meaning |
|---|---|
| `Step(size)` | The size of the step. It is one when it is not given. A negative step is allowed, and the gain is then divided by it. |
| `Samples(count)` | The record length, from 8 to 4096, from the instant of the step. |
| `Grid(tauCells, deadCells)` | The time constants and the dead times of the search: from two to 64 time constants, from one to 64 dead times. The record must hold at least twice `deadCells` samples. |
| `Filter(cutoff)` | The cut-off of the noise filter in hertz. The model passes the same filter. It needs `FixedRate`, and the cut-off is below half the rate. |
| `FixedRate(hertz)` | The sample rate. It is required: the model is returned in seconds over this rate. |

The grid is fixed at compile time. Time constant `i` is `(i + 1) Samples / (2 tauCells)` samples, so the grid runs from `Samples / (2 tauCells)` to `Samples / 2`. Dead time `j` is `j Samples / (2 deadCells)` samples, rounded to the nearest whole sample, so the dead times run from zero to just under `Samples / 2`. With one dead cell the grid holds the dead time zero only.

The configuration refuses, at compile time, a missing `FixedRate`, `Samples` or `Grid`, a call given twice, a step that is not finite or is zero, a record outside 8 to 4096 samples, a grid outside its ranges, a record shorter than twice the dead-time count, a filter without a rate, and a cut-off at or above half the rate. The messages start with `StepFitter: `.

## Use

Once per tick, pass the output sample. The output is measured from the baseline before the step.

```cpp
#include <Utilities/Math/Tuning/Model/StepFitter.h>

using Fit = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Samples(200)
		.Grid(16, 16);
}>;

float OnTick(Fit& fit, float output) {
	if (fit.Step(output) == Tuning::StepFitState::done) {
		return fit.Model().gain;
	}
	return 0.0f;
}
```

The state runs `collecting` for the first `Samples` ticks, then `fitting` for one tick per grid cell, then `done`. A NaN or infinite output makes the state `invalid`, and so does a best cell whose gain is not positive. Once `done` or `invalid`, further samples do not change the state.

`Model()` gives the gain, and the time constant and the dead time in seconds, and is valid only when the state is `done`. The seconds are the samples over `FixedRate`, so the model goes to `Rule::Simc` as it is.

## Method

The model of a unit step at sample zero is the sampled first-order response with the dead time `d` in whole samples: `x[n] = 1 - a^(n - d)` from `n = d` on and zero before, with `a = exp(-1 / tau)` the exact sampled pole. The fit's filter is the backward-Euler recurrence of `Filter/LowPassFilter.h`, with the time constant `rate / cut-off` in samples, applied to both the record and the model:

    y[n] = p y[n-1] + q x[n],   p = T / (T + 1),   q = 1 / (T + 1),   T = rate / cut-off

For each cell the gain is the least-squares gain of the filtered record `y` on the filtered unit response `g`: `K = sum(y g) / (u sum(g^2))`, with `u` the step. The cell with the largest `sum(y g)^2 / sum(g^2)` has the least residual sum of squares, since the total of `y^2` is the same for every cell.

The poles `exp(-1 / tau)` and the grid's time constants are computed at compile time, and the filter's coefficients too, so a tick costs one pass over the record and no exponential or trigonometric call.

The grid's dead times are whole samples, so a fitted dead time is a grid value. A true dead time between two grid values is fitted to one of the grid values, and the grid's spacing is `Samples / (2 deadCells)` samples.

## Sources

- The least-squares gain and the residual are the closed forms of a linear regression on the unit response `g(t)` (the model is linear in `K`).
- The filter is the recurrence of `Filter/LowPassFilter.h`.
- The first-order step response is the exact sampled response of `1 / (tau s + 1)` to a step, with the dead time of [StepTwoPoint](StepTwoPoint.md).
