# Control

Four discrete controller blocks, each built with a builder in the `Control` namespace: the state-space block with run-time state feedback,
the active disturbance rejection controller (ADRC), the discrete super-twisting sliding-mode controller, and the Smith predictor around a
PID controller. Each block has its own page with the equations, the configurations, the accuracy checks and the measured size. The PID
controller itself is on its own page under `PID/`.

## Choosing a block

| Block | Use it when | Number types | Smallest size row (M4 text / RAM, M0+ text / RAM, -Os) | Largest size row |
| --- | --- | --- | --- | --- |
| `StateSpace` ([page](StateSpace.md)) | the plant is a linear model `x[k+1] = A x + B u` that you have, and the gains come from an offline design | `float`, `double` | one state, scalar update: 108 / 8, 1216 / 8 | four states, two inputs, two outputs, feedback and reference, float: 692 / 64, 2940 / 64 |
| `Adrc` ([page](Adrc.md)) | the plant's dynamics are unknown or changing, the input gain `b0` is a rough estimate, and a first- or second-order observer of the total disturbance is enough | `float`, `double` | first order, proportional law and observer, float: 104 / 32, 2452 / 32 | second order, output limits, rate limit and disturbance clamp, float: 268 / 64, 3216 / 64 |
| `SuperTwisting` ([page](SuperTwisting.md)) | a sliding variable is driven to zero in finite time under a bounded perturbation, and the perturbation bound is known | `float`, `double` | the two gains as given, fixed rate, float: 112 / 16, 3824 / 16 | perturbation bound, output limits and output rate limit, float: 196 / 32, 3952 / 32 |
| `Smith` ([page](Smith.md)) | the plant has a dead time that is known, roughly constant, and a first-order (optionally integrating) model describes it without the delay | `float`, `double` | first order, a delay of four periods, proportional, float: 176 / 96, 208 / 96 | integrator, run-time delay setter, proportional-integral, float: 264 / 112, 328 / 112 |

The size rows are the cost of the block's own code and state at `-Os`, on the Cortex-M4 with the hard float unit and on the Cortex-M0+
with the soft float library. The RAM column is the state the block holds, and the Smith row includes its delay line. Each row is measured
by the size probes of its block's `.test/size` folder.

## Setters and the tick

A block's setters and its tick (`Resolve`, `Update`, `Control`) share the block's fields, and the blocks have no lock. Call them from one
context. A setter that stores more than one field (the ADRC input gain with its reciprocal, the super-twisting gains k1 and k2, the state
matrices of `StateSpace`) is not atomic: a tick that runs between its stores, from an interrupt for example, sees the new value of one field
and the old value of the other. Either call the setters and the tick from the same context, or stop the tick while a setter runs.

## Number types

Every controller block is floating point only: `float` or `double`, and any other type is refused at compile time. A fixed-point (IQ)
form is not built for any of them, for a reason per block:

- `StateSpace`: the state and the matrix products have no range that the block can declare, so no bound on them is given.
- `Adrc`: the observer's states peak during transients well above the output limits, so a fixed-point form would saturate in the
  observer, and the block carries no range checks for that.
- `SuperTwisting`: the square root of the sliding variable and the product of the sign gain with the period need range checks that the
  block does not carry.
- `Smith`: the prediction sum `y + ym - ymd` depends on the measurement, which has no declared range, and `Resolve` has no refusal path
  for an intermediate that leaves the range.

## Not built: TrackingDifferentiator (issue #97)

The tracking differentiator of Han's ADRC (the fhan function) is deferred to issue #97. The restatement of it that was found has an
inconsistency between its step `h` and its filter constant `h0`, so it is not accepted, and the ADRC ships without the module. A
configuration that uses the tracking differentiator is therefore not built in this set; the `Adrc` page says the same.

## Examples

The smallest configuration of each block, as its page gives it. Each example is compiled by the wiki snippet check.

The state-space block, one state:

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

using Smallest = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<1, 1, float>{{0.9f}}, Matrix<1, 1, float>{{0.1f}}, Matrix<1, 1, float>{{1.0f}}, Matrix<1, 1, float>{{0.0f}})
		.FixedRate(1000);
}>;
```

The ADRC, first order with the proportional law:

```cpp
#include <Utilities/Math/Control/Adrc/Adrc.h>

using Smallest = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;
```

The super-twisting controller, with the two gains as given:

```cpp
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>

using Smallest = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Gains(1.0f, 0.5f)
		.FixedRate(1000);
}>;
```

The Smith predictor, a first-order model with a delay of four periods around a proportional controller:

```cpp
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>

using Smallest = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.NominalDelay(4);
}>;
```

## Pages

- [StateSpace](StateSpace.md): the discrete state-space block and its state feedback.
- [Adrc](Adrc.md): the active disturbance rejection controller, the linear observer and the proportional-derivative law.
- [SuperTwisting](SuperTwisting.md): the discrete super-twisting sliding-mode controller.
- [Smith](Smith.md): the Smith predictor around a PID controller.
