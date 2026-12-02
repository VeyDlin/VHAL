# RadialBasisNetwork

A radial-basis-function network: its value is the sum of weighted Gaussian basis functions on a grid of centres. The output is a
feedforward value, for example the value that a `PID::Controller` takes through `SetFeedforward`.

The header is `Utilities/Math/Learning/RadialBasisNetwork.h`. The number type is `float`, `double` or `IQ<Q>`, given once in the builder.

## Equations

A centre `c_i` of an axis with `n` centres from `low` to `high` is `c_i = low + i (high - low) / (n - 1)`, for `i` from 0 to `n - 1`.
Its basis function, with width `s`, is

    phi_i(x) = exp(-(x - c_i)^2 / (2 s^2))

The width `s` is the spacing of the axis, `(high - low) / (n - 1)`, unless `Width` gives it. The Gaussian is the form that Broomhead and
Lowe (1988, section 3) choose for the radial function, with its scale set by the width. The output is the weighted sum

    f(x) = sum_i w_i phi_i(x)

with the sum over the centres of the grid. With two axes, a basis function is the product of the two axes' basis functions,
`phi_ij(x, y) = phi_i(x) phi_j(y)`, and the weight of the pair `(i, j)` is at index `i * countY + j`.

The interpolating form of the network, `s(x) = sum_j lambda_j phi(||x - y_j||)`, is Broomhead and Lowe (1988), section 2, eq. (2.2).

The input is clamped to the interval of the grid before the basis functions are evaluated. An input beyond the grid has the output of
the nearest edge.

The exponential of a `float` or `double` network is `ConstexprMath::Exponential`, so no library call runs at run time. Its relative error is
1e-6 for `float` and 1e-14 for `double` (`ConstexprMath.h`). The exponential of an `IQ<Q>` network is `exp(IQ)` (`IQExp.h`), below 2.2 LSB
for `Q` up to 28.

## The learning law

The learning law is derived here from the gradient step on the squared output error, `J = e^2 / 2` with `e` the amount the output should
add. Its gradient in `w` is `-e phi(x)`, so the descent step is

    w <- w + gamma e phi(x)

and its sampled form, with the sampling time `Ts = 1 / hertz`, is `w_i(k+1) = w_i(k) + Ts gamma phi_i(x_k) e_k`. The error `e` is the
feedback term of the controller: when the feedback has to supply a positive correction, the feedforward is too small, and the weights
grow where the basis is large. This is the feedback-error arrangement described in the words of this page; its origin is not cited here.

One update at a fixed input multiplies the error by `1 - Ts gamma sum_i phi_i^2`, which keeps the error from growing when
`0 < Ts gamma N < 2`. Since `phi_i` is at most 1, `Ts gamma N < 2` is the condition the builder checks, and `SetLearningRate` refuses a
gain that breaks it.

`WeightBound(W)` is a modelling rule of the caller, not a saturation: each weight is clamped to `[-W, W]` after each learning step, and
`SetWeight` refuses a value beyond `W`. With `N` centres the output is then within `N W`.

## One axis, eight centres, float, learning

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <Utilities/Result/ResultStatus.h>

using Learner = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(8, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.WeightBound(4.0f)
		.Freezable();
}>;

Learner network;

// Once per tick: the basis of the reference, then the step with the feedback term of the controller.
float feedforwardAndLearn(float reference, float feedbackTerm) {
	network.Update(reference);
	network.Learn(feedbackTerm);
	return network.Output();
}

// The setters of the learning law. A refused value keeps the old one.
ResultStatus setGain(float gain) {
	return network.SetLearningRate(gain);
}

ResultStatus setBound(float bound) {
	return network.SetWeightBound(bound);
}

void freeze(bool value) {
	network.SetFrozen(value);
}
```

`Learn` moves each weight by `Ts gamma phi_i(x) e`, with the basis of the last `Update`. A frozen network keeps its weights. `Learning`
needs `FixedRate`, and `Freezable` needs `Learning`. A non-finite feedback term is ignored, and so is a weight whose step is not finite
(the basis of a NaN input), so the weights hold and no NaN reaches the state.

`Reset()` restores the configured initial weight of every weight (clamped to the weight bound, when there is one) and clears the output.
The gain, the rate, the weight bound and the freeze are kept.

`SetLearningRate(g)` returns `invalidParameter` for a gain that is not finite or is below zero, and for a step `Ts g N` at or above 2;
it returns `outOfRange` for a step `Ts g` that does not fit the number type. The gain itself is kept in the setup type (float for float
and IQ), so a gain above the range of the type is valid when its step fits. `SetWeightBound(w)` returns `invalidParameter` for a bound
below zero and `outOfRange` when `N w` does not fit the type; a lowered bound clamps the weights already held.

## Context

The network's state is not atomic. `Update`, `Learn`, `Reset`, `SetFrozen` and the setters share it, so the caller runs them in one
context, or serializes them. An interrupt that calls `Learn` while a thread calls `SetWeightBound` can see some weights clamped to the
old bound and others to the new one, so the output can exceed `N` times the new bound. This is the same contract as `StateSpace`
(`Control/README.md`).

## The IQ form

An `IQ<Q>` network needs `WeightBound`: its output is bounded by `N W`, which the builder checks against the range of the type
(`2^(31 - Q)`). Each axis has a span, and the basis argument `d^2 / (2 s^2)` at the span must fit the type, with `1 / (2 s^2)` also
inside it. These are computed in `double` from the builder's values, so that no intermediate saturates silently. The weight update is
formed in raw units with 64-bit precision and rounded once, after the clamp, so a step below one LSB is kept at any weight.

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using IqLearner = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.WeightBound(1.0f);
}>;

IqLearner network;

void tick(float reference, float feedbackTerm) {
	network.Update(IQ<24>::FromFloat(reference));
	network.Learn(IQ<24>::FromFloat(feedbackTerm));
}
```

The run-time value of an `IQ` is taken with `FromFloat`: the constructor from a `float` is `consteval`, so it takes constants only.

## The sigma modification is deferred

The sigma modification (a leak term of the learning law) is not in this module yet: its source is not read. The builder refuses
`SigmaModification`, so a configuration that names it does not compile. The refusal message is `RBF: the sigma modification is deferred`.
The size table's largest configuration (8 by 8 centres, double, the learning law, the weight bound and the freeze) does not include it.

```text
Learning::RadialBasisBuilder<double>()
	.Centres(8, 8, -3.5, 3.5, -2.0, 2.0)
	.Learning(0.5)
	.SigmaModification(0.01)   // refused: RBF: the sigma modification is deferred
	.WeightBound(4.0)
	.Freezable()
	.Weights(0.0)
	.FixedRate(1000);
```

## One axis, four centres, float

The smallest configuration: four centres on `[-1, 1]`, the output only and no learning.

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Smallest = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;

Smallest network;
```

## One axis, eight centres, double, with the width and the weights

The width replaces the spacing for every basis function. `Weights` gives the initial value of every weight.

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Wide = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(8, -3.5, 3.5)
		.Width(0.75)
		.Weights(0.0);
}>;

Wide network;
```

## Two axes, a tensor grid

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Grid = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(3, 3, -1.0f, 1.0f, -1.0f, 1.0f);
}>;

Grid network;
```

## Use, once per tick

`Update` evaluates the basis functions at the input and stores the output. `Output` returns the value of the last `Update`. A network
with one axis takes one input, and a network with two axes takes two. `Weight(index)` reads one weight (zero beyond the grid), and
`Reset()` restores the configured weights (see the learning law).

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Smallest = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;

Smallest network;

float feedforwardValue(float reference) {
	network.Update(reference);
	return network.Output();
}
```

## Setters

`SetWeight(index, value)` sets one weight and returns a `ResultStatus`. A refused value keeps the old weight:

- `invalidParameter`: the index is beyond the grid, or the value is not finite;
- `outOfRange`: the value does not fit the number type, or, with a `WeightBound`, its magnitude is above the bound.

```cpp
#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <Utilities/Result/ResultStatus.h>

using Smallest = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;

Smallest network;

ResultStatus setWeightOfCentre(float value) {
	return network.SetWeight(2, value);
}
```

## Builder rules

Each message starts with `Learning: `, and names the module that breaks a rule:

- `Centres` is given once, it needs at least two centres on each axis, and the number of centres fits a 32-bit index;
- a centre is finite, fits the number type, and the high centre is above the low one;
- `Width` is given once, is finite, fits the number type, and is above zero;
- `Weights` is given once, and its value is finite and fits the number type;
- a network without `Centres` is refused;
- `Learning` is given once, its gain is finite and not below zero; `FixedRate` is given once and is above zero;
- `Learning` needs `FixedRate`, and `Freezable` is given once and needs `Learning`;
- the step `Ts gamma` must fit the number type, and `Ts gamma N` must be below 2, both checked on the finished network;
- `WeightBound` is given once, is finite, fits the number type, and is above zero; `N W` must fit the number type;
- an `IQ` network needs `WeightBound`;
- the inverse width `1 / (2 s^2)` must fit the number type, and the basis argument (the span squared, and the span squared times the
  inverse) must fit it too, for every number type, checked on the finished network;
- `SigmaModification` is refused with `RBF: the sigma modification is deferred`.

## Tests

`.test/TestRadialBasisApproximation.cpp`: the approximation in double, by solving `Phi w = f` with the LU decomposition of
`Matrix/Lu.h`. The first check is exact representation: a target in the span of the eight-centre basis on `[-1, 1]` is recovered from
its grid values to 1e-10 in each weight, and the output to 1e-9. The bound comes from the symbol of the Toeplitz basis matrix, whose
condition number is at most 70, and is derived in the test's header comment. The second check interpolates `sin(x)` on `[-pi, pi]` with
8, 16 and 32 centres at spacing `h` and width `s = h`. The error is measured on 401 points and must fall as the grid is refined. No bound
is claimed for it: the constants of the Gaussian interpolation bound are not read, so the figure is a measured rate, not a guarantee.

`.test/TestRadialBasisClosedLoop.cpp`: the network as the feedforward of a `PID::Controller` on the single link
`Simulation/Mechanics/GravityLink.h`, whose gravity moment `m g l cos(theta)` is the load the network learns. The PD takes the angle
(`Kp` 2 N m/rad, `Kd` 0.12 N m s/rad), its output is the torque limited to plus or minus 1 N m, and the feedback term (the output less the
feedforward) is the error of the learning law at `gamma` 5 and 1 kHz. The reference is a sine of 0.6 rad and 4 s period, run four times
from rest with the weights kept. The checks are the directions only: the RMS tracking error falls from run to run, the last run is below
the run with no feedforward (measured on the host: 0.0255, 0.0091, 0.0076 and 0.0073 rad, against 0.2198 rad with no feedforward), and the
output at a fixed input does not change while the network is frozen at the torque limit, and does change while it is not. Every weight
is checked against the weight bound at each tick. The torque is the command of the shared `Simulation/Motors/TorqueSource.h` block.

No bound is claimed for the closed loop. The ultimate bound of the learning law is not available in this build: the bound needs the leak
term of the learning law (the sigma modification), which is deferred, so the bound is not checked here.
