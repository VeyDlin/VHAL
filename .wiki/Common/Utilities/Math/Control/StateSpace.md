# StateSpace

The discrete state-space block: `x[k+1] = A x[k] + B u[k]`, `y[k] = C x[k] + D u[k]`, with an optional state feedback
`u = Nbar r - K xhat` and its reference gain Nbar. The state count, the input count and the output count are the sizes of the
matrices given to `System`, so they are written once.

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>
```

## Configurations

The smallest is a one-state open system: no feedback and no reference.

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

using Smallest = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<1, 1, float>{{0.9f}}, Matrix<1, 1, float>{{0.1f}}, Matrix<1, 1, float>{{1.0f}}, Matrix<1, 1, float>{{0.0f}})
		.FixedRate(1000);
}>;
```

The largest has four states, two inputs and two outputs, with state feedback and a reference gain. The matrices are illustrative
values with the closed loop's eigenvalues inside the unit circle; they are not a design.

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

constexpr Matrix<4, 4, float> a4{{0.9f, 0.1f, 0.0f, 0.0f, 0.0f, 0.9f, 0.1f, 0.0f, 0.0f, 0.0f, 0.8f, 0.1f, 0.0f, 0.0f, 0.0f, 0.8f}};
constexpr Matrix<4, 2, float> b4{{0.1f, 0.0f, 0.0f, 0.1f, 0.0f, 0.1f, 0.1f, 0.0f}};
constexpr Matrix<2, 4, float> c4{{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}};
constexpr Matrix<2, 2, float> d4{{0.0f, 0.0f, 0.0f, 0.0f}};
constexpr Matrix<2, 4, float> k4{{0.2f, 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.2f, 0.1f}};
constexpr Matrix<2, 2, float> nbar4{{0.5f, 0.0f, 0.0f, 0.5f}};

using Largest = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(a4, b4, c4, d4)
		.StateFeedback(k4)
		.Reference(nbar4)
		.FixedRate(1000);
}>;
```

The modules are `System(A, B, C, D)` (required), `StateFeedback(K)`, `Reference(Nbar)` and `FixedRate(hz)` (required). The
builder before `System` has only `System`. A builder without `System`, or without `FixedRate`, does not compile, and the
diagnostic names the missing call. `StateFeedback` takes K of the input count by the state count; a K of another size does not
compile and the message says so.

`FixedRate` is informative. The discrete matrices already hold the tick period, and the block's arithmetic does not read the rate, so
two blocks with the same matrices and different rates give the same outputs. The rate is required so that the configuration states
the period the matrices were designed for.

The LQR regulator that the tests check (`CheckLqrRegulator`) is self-consistent: no published example confirmed its numbers. Its
gains come from an offline design. The block does not solve the Riccati equation; the test does.

## Use

The smallest block takes the input and returns the output of the state before the step:

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

using Smallest = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<1, 1, float>{{0.9f}}, Matrix<1, 1, float>{{0.1f}}, Matrix<1, 1, float>{{1.0f}}, Matrix<1, 1, float>{{0.0f}})
		.FixedRate(1000);
}>;

float Step(float input) {
	static Smallest plant;
	return plant.Update(input);   // y = C x + D u of the state before the step, then x = A x + B u
}
```

A block of any size takes its input as a column and returns its output as a column:

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

using Plant = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{1.0f, 1.0f, 0.0f, 1.0f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{1.0f}})
		.FixedRate(1000);
}>;

ColumnVector<1, float> Step(const ColumnVector<1, float>& input) {
	static Plant plant;
	return plant.Update(input);
}
```

With feedback, the input comes from the controller, and the estimate `xhat` is the caller's (an observer or the measured state):

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

using Closed = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{0.5f, 0.1f, 0.0f, 0.8f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.StateFeedback(Matrix<1, 2, float>{{0.2f, 0.5f}})
		.Reference(Matrix<1, 1, float>{{0.3f}})
		.FixedRate(1000);
}>;

float Step(float reference, const ColumnVector<2, float>& estimate) {
	static Closed loop;
	ColumnVector<1, float> target{};
	target(0, 0) = reference;
	ColumnVector<1, float> command = loop.Control(target, estimate);   // u = Nbar r - K xhat
	return loop.Update(command)(0, 0);
}
```

The state is advanced by `Update` only. The caller holds the estimate and passes it to `Control` each tick.

## Members

Each public member, with its own example:

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

using Loop = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{0.5f, 0.1f, 0.0f, 0.8f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.StateFeedback(Matrix<1, 2, float>{{0.2f, 0.5f}})
		.Reference(Matrix<1, 1, float>{{0.3f}})
		.FixedRate(1000);
}>;

ResultStatus Retune(Loop& loop) {
	return loop.SetGains(Matrix<1, 2, float>{{0.1f, 0.4f}});   // K, M by N
}

ResultStatus RetuneReference(Loop& loop) {
	return loop.SetReferenceGain(Matrix<1, 1, float>{{0.5f}});   // Nbar, M by P
}

float Feedback(const Loop& loop, float reference, const ColumnVector<2, float>& estimate) {
	ColumnVector<1, float> target{};
	target(0, 0) = reference;
	return loop.Control(target, estimate)(0, 0);   // u = Nbar r - K xhat (the block with both modules)
}
```

`Control(estimate)` alone is the block with `StateFeedback` and no `Reference` (u = -K xhat); `Control(target)` alone is the block with
`Reference` and no feedback (u = Nbar r). `Update(ColumnVector)` takes the input as a column for any sizes; `Update(float)` takes a
scalar for a block with one input and one output.

```cpp
#include <Utilities/Math/Control/StateSpace/StateSpace.h>

using Feedback = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{0.5f, 0.1f, 0.0f, 0.8f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.StateFeedback(Matrix<1, 2, float>{{0.2f, 0.5f}})
		.FixedRate(1000);
}>;

float Command(const Feedback& loop, const ColumnVector<2, float>& estimate) {
	return loop.Control(estimate)(0, 0);   // u = -K xhat
}
```

## Accuracy

The checks are in `TestStateSpace`, on float and double. The recurrences are written in the checks as hand values: a one-state
system from rest with a unit input (outputs 0, 0.1, 0.19, 0.271), a double integrator with a feedthrough (outputs 1, 1, 2), and a closed
loop with feedback and a reference gain (inputs 0.3, 0.15, 0.099, 0.0837; outputs 0, 0, 0.03, 0.054). The float bound is 5e-6 and the double bound is 1e-12: each element of a
step is a sum of at most N + M products of values below 4 in magnitude, and four steps with matrices of norm at most 1.5 keep
the rounding error below the bound. A NaN or an infinite gain is refused with `invalidParameter` and the old gain stays.

## Size

The cost is the block's own code and state, measured against a loop of the same shape with the block replaced by the identity
(`Control/StateSpace/.test/size/Size.cmake`). The float rows are on float, the double row on double; the M4 rows use the hard
single-precision FPU.

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| One state, float, scalar `Update` (smallest) | 108 | 8 | 1216 | 8 |
| Typical: two states, one input, one output, state feedback, float | 212 | 16 | 2520 | 16 |
| Four states, two inputs, two outputs, feedback and reference, float (largest) | 692 | 64 | 2940 | 64 |
| Four states, two inputs, two outputs, feedback and reference, double | 1224 | 128 | 5152 | 128 |

The RAM is the state and the gains that the block holds (K and Nbar, each a matrix of the number type), with the alignment of the
object. The system matrices are constants of the configuration and take no RAM. The block has no IQ form, so it has no IQ row.
