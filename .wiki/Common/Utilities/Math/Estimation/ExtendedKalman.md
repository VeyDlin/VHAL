# Extended Kalman

An extended Kalman filter for a nonlinear model. The header is `Utilities/Math/Estimation/Kalman/ExtendedKalman.h`, with the builder in
the same file. The model and its Jacobian are types with static functions, and the sizes come from the model: the state has the size
of the result of `Transition`, the input has the size of its second argument, and the measurement has the size of the result of
`Output`.

The equations are those of Welch and Bishop, "An Introduction to the Kalman Filter", UNC TR 95-041 (updated 2004), section 2: the
prior `x~ = f(x^, u)` (eq 2.3) with `P- = F P F' + Q`, where `F = df/dx` at `x^` (eq 2.5); the predicted measurement `z~ = h(x~)` (eq
2.4) with `H = dh/dx` at `x~` (eq 2.6); and the update `x^ = x~ + K (z - z~)` (eq 2.13), with the gain `K = P- H' (H P- H' + R)^-1` (eq
1.11) and `P = (I - K H) P-` (eq 1.13).

The noise is additive: the matrices W and V of eqs 2.5 and 2.6 are the identity, so the process noise `Q` and the measurement noise `R`
are the whole noise. The noise is given to the builder and is a constant of the type; it is not set at run time.

## The model and the Jacobian

The model holds `f(x, u)` and `h(x)` (eqs 2.1 and 2.2). The Jacobian holds `F` and `H` (eqs 2.5 and 2.6). A model without `Transition`
or `Output`, and a Jacobian whose matrices do not have the sizes of the model, are refused at compile time: the diagnostic names the
concept that fails.

## Smallest and largest configurations

The pendulum has the state `(theta, omega)`, the input is the torque, and the measurement is the sine of the angle, which is nonlinear.
The first configuration takes the noise and the measurement noise as builder steps, with no Joseph form. The second adds the Joseph
covariance update.

```cpp
#include <Utilities/Math/Estimation/Kalman/ExtendedKalman.h>
#include <cmath>

struct PendulumModel {
	static ColumnVector<2, float> Transition(const ColumnVector<2, float>& x, const ColumnVector<1, float>& u) {
		return ColumnVector<2, float>{{
			x(0, 0) + 0.01f * x(1, 0),
			x(1, 0) + 0.01f * (-10.0f * std::sin(x(0, 0)) - 0.1f * x(1, 0) + u(0, 0))
		}};
	}


	static ColumnVector<1, float> Output(const ColumnVector<2, float>& x) {
		return ColumnVector<1, float>{{ std::sin(x(0, 0)) }};
	}
};

struct PendulumJacobian {
	static Matrix<2, 2, float> Transition(const ColumnVector<2, float>& x, const ColumnVector<1, float>&) {
		return Matrix<2, 2, float>{{ 1.0f, 0.01f, -0.1f * std::cos(x(0, 0)), 0.999f }};
	}


	static Matrix<1, 2, float> Output(const ColumnVector<2, float>& x) {
		return Matrix<1, 2, float>{{ std::cos(x(0, 0)), 0.0f }};
	}
};

using Pendulum = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<float>()
		.Model<PendulumModel>()
		.Jacobian<PendulumJacobian>()
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(0.01f);
}>;

using PendulumJoseph = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<float>()
		.Model<PendulumModel>()
		.Jacobian<PendulumJacobian>()
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(0.01f)
		.JosephForm();
}>;

Pendulum pendulum;
PendulumJoseph pendulumJoseph;

void Loop(float command, float measured) {
	pendulum.Predict(ColumnVector<1, float>{{ command }});
	pendulum.Update(measured);
	pendulumJoseph.Predict(ColumnVector<1, float>{{ command }});
	pendulumJoseph.Update(measured);
}
```

The first configuration turns on the model and its Jacobian as builder steps, with the process noise and the measurement noise; it has
no Joseph form. The second turns on the Joseph covariance update with `.JosephForm()`.

Each tick, `Predict(u)` and then `Update(z)`. `Predict` takes the input as a column vector, or as a number when the input has one element.
`Update` returns `ResultStatus::singular`, and keeps the state and the covariance, when the innovation covariance is not positive
definite.

## Cost

Measured with the estimator size table (`Common/Utilities/Math/Estimation/.test/size`), at -Os, the same program minus the baseline. The
state, the covariance and the gain are the RAM; the model's own code is not in the table, because the table's model is polynomial.

| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Extended Kalman, float (two states, one output, the model and the Jacobian) | 700 | 36 | 4304 | 36 |
| Extended Kalman, float (the same with the Joseph covariance form) | 960 | 36 | 4484 | 36 |
