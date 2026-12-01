# HillClimber

A non-blocking perturb-and-observe search for the maximum of a measured objective. The caller asks for a point, applies it, measures the objective and reports it. Each report makes one decision, so a control tick does a bounded amount of work. The climber never stops: it keeps the best point it has measured and keeps probing around it.

```cpp
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>
```

## Method

The first point is the start, and its objective is measured first. Each later candidate is one step from the current point, in the current direction.

- An improvement moves the climber onto the candidate and keeps the direction.
- A reversal (the candidate is not better) keeps the climber where it is and flips the direction.

With `AdaptiveStep` an improvement multiplies the step by `Grow`, and a reversal multiplies it by `Shrink`. The step is kept between `MinStep` and `MaxStep`.

For a fixed step the final distance to the peak is at most half the step: a candidate toward the peak is an improvement exactly when the climber is more than half a step away from it, so once it is within half a step both directions are reversals. The bound is derived in the test (`TestHillClimber.cpp`), and the float rounding adds a stated drift.

The configuration needs `Grow * Shrink < 1`. With that product the step falls near the peak, and the climber settles within `MinStep / 2` of it.

## Configuration

The configuration is a captureless lambda that returns a `HillClimberBuilder`. Each call of the builder is given once. `Start` and `Step` are required. `AdaptiveStep` is a module: without it the step is fixed.

Smallest:

```cpp
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>

using Climber = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.9f)
		.Step(0.05f);
}>;
```

Turns on: the start and the step. The step does not change.

Adaptive:

```cpp
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>

using Climber = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.9f)
		.Step(0.05f)
		.AdaptiveStep(1.2f, 0.5f, 0.01f, 0.2f);
}>;
```

Turns on: the step module. `Grow` is above one, `Shrink` is in the open interval from zero to one, `Grow * Shrink` is below one, `0 < MinStep <= MaxStep`, and the first step lies between them. Each is checked at compile time, and a violation is refused with its message.

## Use

Each tick, the caller reports the objective measured at the point of the previous tick and asks for the point of this tick.

```cpp
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>

using Climber = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.9f)
		.Step(0.05f)
		.AdaptiveStep(1.2f, 0.5f, 0.01f, 0.2f);
}>;

// The objective measured at the point of the previous tick goes in first, and the point of this tick comes out. The first report
// measures the start, so the first tick reports nothing before it asks for the start.
float TickOfClimber(Climber& climber, float measured, bool measuredValid) {
	if (measuredValid) {
		climber.Report(measured);
	}
	return climber.Request();
}
```

`Request()` returns the point to apply. The same point is returned until it is reported.

`Report(value)` takes the objective measured at the requested point and returns `ResultStatus`. A value that is not finite, or a report without a request, is refused with `invalidParameter`, and the climber does not move.

`Position()` is the point the climber stands on, which is the best point measured so far. `Value()` is the objective there (zero before the start is measured). `StepSize()` is the step of the next candidate.

```cpp
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>
#include <Utilities/Result/ResultStatus.h>
#include <limits>

bool RefusesNonFinite() {
	using Climber = Tuning::HillClimber<+[] {
		return Tuning::HillClimberBuilder<float>()
			.Start(0.9f)
			.Step(0.05f);
	}>;

	Climber climber;
	const float point = climber.Request();
	const bool refused = climber.Report(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter;
	return refused && climber.Request() == point;
}
```

## Accuracy

With a fixed step, after the climber has settled, its distance to a peak of a concave objective is at most half the step, plus the rounding of the positions and the objective values. With `AdaptiveStep` and `Grow * Shrink < 1`, the climber settles within `MinStep / 2` of the peak, and the step falls to `MinStep`. The settling time is bounded by the number of decisions that the step can take to fall (derived in the test).

The objective is maximised. A minimum is found by reporting its negative.

## Size

The probes of `Tuning/.test/size/` (`m4_hill_*`, `m0_hill_*`) give the flash cost of the fixed and the adaptive climber on Cortex-M4 with the FPU, and on Cortex-M0+ with soft float, at `-Os`. The climber's state (the current point, its value, the candidate, the step and three flags) lives in the caller's object, so the linked image adds no data or bss.
