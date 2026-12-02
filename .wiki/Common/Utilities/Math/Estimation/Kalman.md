# Kalman

A linear Kalman filter of a fixed-size state. The sizes come from the matrices: the transition is N by N, so the state has N elements;
the measurement is M by N, so it has M elements. The header is `Utilities/Math/Estimation/Kalman/KalmanFilter.h`, with the builder in
`Utilities/Math/Estimation/Kalman/KalmanBuilder.h`.

The equations are those of Welch and Bishop, "An Introduction to the Kalman Filter", UNC TR 95-041 (updated 2004): the time update
`x- = F x + B u` and `P- = F P F' + Q` (their eqs 1.9 and 1.10), the gain `K = P- H' (H P- H' + R)^-1` (eq 1.11), the update
`x = x- + K (z - H x-)` (eq 1.12) and `P = (I - K H) P-` (eq 1.13).

## Smallest configuration

Two states, one scalar measurement, predict and update. No control input.

```cpp
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>

using PositionFilter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f);
}>;

PositionFilter positionFilter;

void Loop(float measuredPosition) {
	positionFilter.Predict();
	positionFilter.Update(measuredPosition);
	float position = positionFilter.State()(0, 0);
	(void)position;
}
```

## Control input

With a control matrix `B` the time update takes the input: `Predict(u)`.

```cpp
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>

using Large = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f)
		.Control(Matrix<2, 1, float>{{0.0f, 0.01f}});
}>;

Large large;

void Loop(float measured, float command) {
	large.Predict(ColumnVector<1, float>{{command}});
	large.Update(measured);
}
```

## Builder

| Step | Meaning | Size taken from |
|------|---------|-----------------|
| `KalmanBuilder<T>()` | The number type, `float` or `double` | |
| `.Transition(F)` | The transition `F`, N by N. It comes first | N |
| `.Process(Q)` | The process noise `Q`, N by N. It follows `Transition` | N |
| `.Measurement(H, R)` | The measurement matrix `H`, M by N, and the measurement noise `R`: a number for one measurement (M = 1), or an M by M matrix. It follows `Process` | M |
| `.Control(B)` | The control matrix `B`, N by K. It follows `Measurement`, and it is set once | K |
| `.JosephForm()` | The Joseph covariance update, set once. It follows `Measurement` | |

The steps are typed: each returns a type that carries the sizes it has fixed, so a `Process` cannot precede a `Transition`, and a
matrix of the wrong width does not match the `Measurement` step. The filter is defined by a lambda that returns the builder, as in the
examples above.

The steady-state gain is not provided by this block.

## Joseph covariance form

`JosephForm()` takes the covariance update `P = (I - K H) P- (I - K H)' + K R K'` in place of `P = (I - K H) P-`. It stays symmetric and
positive semidefinite in finite precision, where the standard form can lose both. The equation is eq. (5c) of arXiv:1702.08061 (Roth et
al., "The Ensemble Kalman Filter: A Signal Processing Perspective"), as restated there, citing Bucy and Joseph, "Filtering for Stochastic
Processes with Applications to Guidance" (1968). The original was not read. With the optimal gain the two forms are equal.

```cpp
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>

using Stable = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f)
		.Control(Matrix<2, 1, float>{{0.0f, 0.01f}})
		.JosephForm();
}>;

Stable stable;

void Loop(float measured, float command) {
	stable.Predict(ColumnVector<1, float>{{command}});
	stable.Update(measured);
}
```

## Steady state

`SteadyState(tolerance)` replaces the covariance recurrence by its limit. The builder iterates the recurrence of the filter at compile
time, from `P = 0`: the time update `P- = F P F' + Q` (Welch and Bishop, eq 1.10), the gain `K = P- H' (H P- H' + R)^-1` (eq 1.11) and
`P = (I - K H) P-` (eq 1.13). It stops when the gain changes by at most `tolerance` times the larger of one and the gain's largest element
(default `1e-6`). The inverse of the innovation covariance is the Cholesky factor and inverse of `Matrix/Cholesky.h`, whose status form of
`Factor` and whose `Inverse` are constant expressions; a diagonal that is not positive is refused at compile time. The limit is a constant
of the filter type, and the filter runs with it: the state is predicted by `x- = F x + B u` and updated by `x = x- + K (z - H x-)`, with
no covariance update. `SteadyGainValue()` returns the limit.

A recurrence that does not reach the tolerance within 10000 passes is a compile error: the message reads "Kalman: the steady gain does not
converge within the iteration cap; the filter is not steady". A tolerance of zero or less is refused at compile time too.

The steps of the builder may come in this order: `Transition`, `Process`, `Measurement`, and then `Control`, `JosephForm` or `SteadyState`
in any order. `SteadyState` is computed from the matrices as they are when it is called, and `JosephForm` has no effect on a steady filter.

```cpp
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>

using Steady = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f)
		.Control(Matrix<2, 1, float>{{0.0f, 0.01f}})
		.SteadyState();
}>;

Steady steady;

void Loop(float measured, float command) {
	steady.Predict(ColumnVector<1, float>{{command}});
	steady.Update(measured);
}
```

A steady filter has no covariance and no run-time noise setters: its noise is fixed in the type. `Covariance()`, `ProcessNoise()`,
`MeasurementNoise()`, `SetProcessNoise` and `SetMeasurementNoise` are not declared for it. It stores its state and its gain only, so
`sizeof` of a steady filter is the state plus the gain. The check of the limit is in the test
`TestKalmanSteady.cpp`: for a scalar random walk the limit matches the closed form of the prior covariance, `(q + sqrt(q^2 + 4 q r)) / 2`,
and for a two-state filter the running gain after 5000 ticks matches the limit.

## Members

```cpp
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>
#include <Utilities/Result/ResultStatus.h>

using Position = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f)
		.Control(Matrix<2, 1, float>{{0.0f, 0.01f}});
}>;

Position position;

void Use(float measured, float command) {
	position.Reset();                                                       // zero state and covariance
	position.Reset(ColumnVector<2, float>{{0.0f, 0.0f}},
		Matrix<2, 2, float>{{1e-2f, 0.0f, 0.0f, 1e-2f}});                   // a given state and covariance
	position.Predict(ColumnVector<1, float>{{command}});                    // time update with the input u
	position.Update(measured);                                              // measurement update, one measurement as a number
	position.Update(ColumnVector<1, float>{{measured}});                    // the same, as a vector of M elements

	float estimate = position.State()(0, 0);                                // the state x
	float variance = position.Covariance()(0, 0);                           // the covariance P
	float gain = position.Gain()(0, 0);                                     // the gain K of the last update
	(void)estimate;
	(void)variance;
	(void)gain;

	ResultStatus processStatus = position.SetProcessNoise(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}});
	ResultStatus measurementStatus = position.SetMeasurementNoise(0.02f);
	float processNoise = position.ProcessNoise()(1, 1);
	float measurementNoise = position.MeasurementNoise()(0, 0);
	(void)processStatus;
	(void)measurementStatus;
	(void)processNoise;
	(void)measurementNoise;
}
```

`Predict()` is declared only without a control input, and `Predict(u)` only with one. `Update(z)` with a number is declared only for one
measurement. `Update` returns `ResultStatus::singular`, and keeps the state and the covariance, when the innovation covariance is not
positive definite.

## Run-time setters

| Setter | Refused | Kept |
|--------|---------|------|
| `SetProcessNoise(Q)` | `outOfRange` when an element is not finite; `invalidParameter` when `Q` is not symmetric or a diagonal element is below zero | the old `Q` |
| `SetMeasurementNoise(R)`, a matrix | `outOfRange` when an element is not finite; `invalidParameter` when `R` is not symmetric or a diagonal element is not above zero | the old `R` |
| `SetMeasurementNoise(r)`, one measurement | `outOfRange` for NaN; `invalidParameter` when `r` is not above zero | the old `r` |

## Equivalence with the scalar filter

For one state and one measurement, `Filter/KalmanFilter.h` is the same filter. Started from the state `z0 / h` and the covariance
`r / h^2` that the scalar class takes at its first measurement, the one-state matrix filter in float gives the same estimates bit for bit
(the test compares them with `==` over 50 ticks). The scalar class is kept unchanged.

## Cost

Measured with the size probe at `-Os`, for two states and one measurement in float. The text is the cost over the baseline program, and
the RAM is the instance: the state, the covariance, the gain and the two noise matrices (52 bytes).

| Configuration | Cortex-M4 text | Cortex-M4 RAM | Cortex-M0+ text | Cortex-M0+ RAM |
|---------------|---------------:|--------------:|----------------:|---------------:|
| No control input | 788 | 52 | 4320 | 52 |
| With a control input | 920 | 56 | 4392 | 56 |
| With a control input and the Joseph form | 1128 | 56 | 4568 | 56 |
| With a control input and the steady gain | 312 | 20 | 2544 | 20 |

The steady row's RAM is the state and the gain (16 bytes) and the 4-byte `runCommand` of the probe.

The per-tick work is the matrix products of the two steps, with a single reciprocal for one measurement. There is no `exp` and no libm
call on this path.

## Errors

Each refusal is a compile error that names the missing or wrong step: a `Process` before `Transition`, a `Measurement` matrix of the wrong
width, a `Predict` with an input when no control is configured, and a one-number `Update` for more than one measurement.
