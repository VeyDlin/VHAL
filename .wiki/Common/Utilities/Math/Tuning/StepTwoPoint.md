# StepTwoPoint

A two-point identification of a first-order plus dead time model from a recorded step response. The 28.3 % and the 63.2 % times of the response give the time constant and the dead time, and the change of the output over the step gives the gain. The model goes to the rules of [Rule](Rule.md) (the Simc rule takes a `Fopdt`).

```cpp
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>
```

## Configuration

The configuration is a captureless lambda that returns a `StepTwoPointBuilder`. Each call of the builder is given once.

Smallest:

```cpp
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>

using Identifier = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(8)
		.Tail(1);
}>;
```

Turns on: a unit step, a sample rate of 10 hertz (the model comes out in seconds), a record of 8 samples, and a final value from the last sample.

Typical, with a ten-sample tail:

```cpp
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>

using Identifier = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10);
}>;
```

| Call | Meaning |
|---|---|
| `Step(size)` | The size of the step. The gain is the change of the output divided by this size. |
| `FixedRate(hertz)` | The sample rate. The time constant and the dead time come out in seconds, as the sample counts over this rate. |
| `Samples(count)` | The number of samples of the record, from 8 to 4096. The record is held in the identifier. |
| `Tail(count)` | The last samples whose mean is the final value: from one to half of `Samples`. |
| `Filter(cutoff)` | Refused. A filtered record is identified by the least-squares fit, not by the two-point method, because the two-point method reads the lag of the filter as dead time. |

The configuration refuses, at compile time, a missing call, a call given twice, a step that is not finite or is zero, a fixed rate that is not finite or not above zero, fewer than eight samples, more than 4096 samples, a tail outside its range, and a filter. The messages start with `StepTwoPoint: `.

## Use

The samples are pushed in order, from the instant of the step: the first sample is the baseline. The identification runs when the last sample is pushed, and then `State()` is `done`.

```cpp
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>

using Identifier = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10);
}>;

bool Identify(const float* response, float& timeConstant) {
	Identifier identifier;
	for (uint32 index = 0; index < 150; ++index) {
		identifier.Push(response[index]);
	}

	if (identifier.State() != Tuning::StepTwoPointState::done) {
		return false;
	}

	timeConstant = identifier.Model().timeConstant;
	return true;
}
```

`Push` returns the state. A NaN sample, or a record whose final value does not move in the direction of the step, makes the state `invalid`, and the samples after it do not change that. `Model()` returns a `Fopdt` and needs the state to be `done`.

## Method

The levels are 28.3 % and 63.2 % of the change of the output, with the baseline the first sample. The times are linear interpolations between the samples. With `t28` and `t63` the times at those levels:

- the time constant is `tau = 1.5 (t63 - t28)`, eq. (9) of Vassiljeva, ISS0080 Automation and Process Control, Lecture 5 (2015), section 1.4, "Two-Point Method";
- the dead time is `theta = t63 - tau`, eq. (10) of the same section, and it is not negative: a negative estimate from noise is set to zero;
- the gain is `K = (final value - baseline) / step`, eq. (8) of the same section, where the final value is the mean of the tail.

The factor 1.5 is the rounded value of `1 / (x63 - x28)`, with `x28 = -ln(1 - 0.283)` and `x63 = -ln(1 - 0.632)`, which is 1.499266. For a first-order plus dead time response, the bounds of the estimate are derived in the host test: the tau error is at most `4.9e-4 tau` from the rounding, plus `Ts^2 / (8 T)` for each of the two interpolated times, where `Ts` is the sample period and `T` the time constant. The test checks this with the sample period of 0.01 and 0.1 of the time constant.

The method takes no account of noise. For a noisy record, the least-squares fit of a later block gives the estimate with its error.
