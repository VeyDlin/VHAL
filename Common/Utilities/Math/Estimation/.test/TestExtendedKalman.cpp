#include <Utilities/Math/Estimation/Kalman/ExtendedKalman.h>
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// The extended Kalman filter of Welch and Bishop, "An Introduction to the Kalman Filter", UNC TR 95-041 (updated 2004), section 2. The
// model is x_k = f(x_{k-1}, u_{k-1}) (eq 2.1) and z_k = h(x_k) (eq 2.2), with the noise taken as additive (W and V are the identity, so the
// noise Jacobians of eqs 2.5 and 2.6 are the identity and the process noise enters as Q). The prior is x~ = f(x^, u) (eq 2.3) with the
// covariance P- = F P F' + Q, where F = df/dx at x^ (eq 2.5). The predicted measurement is z~ = h(x~) (eq 2.4) with H = dh/dx at x~ (eq
// 2.6). The update is x^ = x~ + K (z - z~) (eq 2.13), with the gain K = P- H' (H P- H' + R)^-1 (eq 1.11) and P = (I - K H) P- (eq 1.13).
//
// The pendulum, explicit Euler with the step dt = 0.01 s, the gravity over length g/L = 10 per second squared and the damping c = 0.1 per
// second: theta+ = theta + dt omega and omega+ = omega + dt (-(g/L) sin(theta) - c omega + u). The measurement is the sine of the angle,
// h(x) = sin(theta), which is nonlinear, so H = (cos(theta), 0) depends on the state.
//
// Reference 1, one step from x^ = (0.5, 1.0), P = 0.01 I, u = 0, R = 1e-4, Q = diag(1e-6, 1e-4), z = 0.45. The expected values are written
// out from eqs 2.3, 2.5, 2.4, 2.6, 2.13, 1.11 and 1.13 in this test, with the sines and cosines of the test, and the bound is 1e-12.
// The Jacobian is taken at x^ for the prediction: a filter that takes it at the predicted state differs from this reference by about
// 5e-6 in the covariance, so the reference detects that mutant.
//
// Reference 2: the Jacobians of the pendulum against a central difference of the model, step 1e-6, bound 1e-7. The rounding of the
// difference is about 2e-10 and its truncation about 1e-12, so the bound holds with a margin of about 500.
//
// Reference 3: the linear model (F = [[1, 1], [0, 1]], B = (0, 1)', H = (1, 0)) with the constant Jacobians equals the linear Kalman filter
// of Estimation/Kalman/KalmanFilter.h with the same control, bit for bit in double, over 20 ticks: the operations of the two are the same.
//
// Reference 4: the Joseph form and the standard form agree on the pendulum over 200 ticks within 1e-12 in double. The two forms are equal
// in exact arithmetic with the optimal gain, and the difference is the rounding of about 200 updates of 1e-16 each on values below 1.
//
// Refusals of the builder (a model without f or h, a Jacobian of the wrong size) are compile-time checks: see CompileFail.


namespace {


constexpr double pendulumStep = 0.01;
constexpr double pendulumGravity = 10.0;
constexpr double pendulumDamping = 0.1;


// The pendulum model: f(x, u) of eq 2.1 and h(x) of eq 2.2, both static.
struct PendulumModel {
	static ColumnVector<2, double> Transition(const ColumnVector<2, double>& x, const ColumnVector<1, double>& u) {
		const double theta = x(0, 0);
		const double omega = x(1, 0);
		const double torque = u(0, 0);
		return ColumnVector<2, double>{{
			theta + pendulumStep * omega,
			omega + pendulumStep * (-pendulumGravity * std::sin(theta) - pendulumDamping * omega + torque)
		}};
	}


	static ColumnVector<1, double> Output(const ColumnVector<2, double>& x) {
		return ColumnVector<1, double>{{ std::sin(x(0, 0)) }};
	}
};


// The Jacobians F = df/dx (eq 2.5) and H = dh/dx (eq 2.6) of the pendulum model.
struct PendulumJacobian {
	static Matrix<2, 2, double> Transition(const ColumnVector<2, double>& x, const ColumnVector<1, double>&) {
		const double theta = x(0, 0);
		return Matrix<2, 2, double>{{
			1.0, pendulumStep,
			-pendulumStep * pendulumGravity * std::cos(theta), 1.0 - pendulumStep * pendulumDamping
		}};
	}


	static Matrix<1, 2, double> Output(const ColumnVector<2, double>& x) {
		return Matrix<1, 2, double>{{ std::cos(x(0, 0)), 0.0 }};
	}
};


// The linear model: f(x, u) = F x + B u and h(x) = H x, the same as the linear Kalman filter of the next test.
struct LinearModel {
	static ColumnVector<2, double> Transition(const ColumnVector<2, double>& x, const ColumnVector<1, double>& u) {
		const Matrix<2, 2, double> transition{{ 1.0, 1.0, 0.0, 1.0 }};
		const Matrix<2, 1, double> control{{ 0.0, 1.0 }};
		return transition * x + control * u;
	}


	static ColumnVector<1, double> Output(const ColumnVector<2, double>& x) {
		const Matrix<1, 2, double> observation{{ 1.0, 0.0 }};
		return observation * x;
	}
};


struct LinearJacobian {
	static Matrix<2, 2, double> Transition(const ColumnVector<2, double>&, const ColumnVector<1, double>&) {
		return Matrix<2, 2, double>{{ 1.0, 1.0, 0.0, 1.0 }};
	}


	static Matrix<1, 2, double> Output(const ColumnVector<2, double>&) {
		return Matrix<1, 2, double>{{ 1.0, 0.0 }};
	}
};


using Pendulum = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<double>()
		.Model<PendulumModel>()
		.Jacobian<PendulumJacobian>()
		.Process(Matrix<2, 2, double>{{ 1.0e-6, 0.0, 0.0, 1.0e-4 }})
		.Measurement(1.0e-4);
}>;

using PendulumJoseph = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<double>()
		.Model<PendulumModel>()
		.Jacobian<PendulumJacobian>()
		.Process(Matrix<2, 2, double>{{ 1.0e-6, 0.0, 0.0, 1.0e-4 }})
		.Measurement(1.0e-4)
		.JosephForm();
}>;

using Linear = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<double>()
		.Model<LinearModel>()
		.Jacobian<LinearJacobian>()
		.Process(Matrix<2, 2, double>{{ 0.01, 0.0, 0.0, 0.02 }})
		.Measurement(1.0);
}>;

using LinearKalman = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{ 1.0, 1.0, 0.0, 1.0 }})
		.Process(Matrix<2, 2, double>{{ 0.01, 0.0, 0.0, 0.02 }})
		.Measurement(Matrix<1, 2, double>{{ 1.0, 0.0 }}, 1.0)
		.Control(Matrix<2, 1, double>{{ 0.0, 1.0 }});
}>;


}


int main() {
	// Reference 1: one step of the pendulum against the closed forms of this test.
	{
		const double theta = 0.5;
		const double omega = 1.0;
		const double variance = 0.01;
		const double measurement = 0.45;

		const double predictedTheta = theta + pendulumStep * omega;
		const double predictedOmega = omega + pendulumStep * (-pendulumGravity * std::sin(theta) - pendulumDamping * omega);

		const double f00 = 1.0;
		const double f01 = pendulumStep;
		const double f10 = -pendulumStep * pendulumGravity * std::cos(theta);
		const double f11 = 1.0 - pendulumStep * pendulumDamping;
		const double p00 = variance * (f00 * f00 + f01 * f01) + 1.0e-6;
		const double p01 = variance * (f00 * f10 + f01 * f11);
		const double p11 = variance * (f10 * f10 + f11 * f11) + 1.0e-4;

		const double h = std::cos(predictedTheta);
		const double innovationVariance = h * h * p00 + 1.0e-4;
		const double gain0 = p00 * h / innovationVariance;
		const double gain1 = p01 * h / innovationVariance;
		const double residual = measurement - std::sin(predictedTheta);

		Pendulum filter;
		filter.Reset(ColumnVector<2, double>{{ theta, omega }}, Matrix<2, 2, double>{{ variance, 0.0, 0.0, variance }});
		filter.Predict(ColumnVector<1, double>{{ 0.0 }});
		VHAL_CHECK_NEAR(filter.State()(0, 0), predictedTheta, 1e-12);
		VHAL_CHECK_NEAR(filter.State()(1, 0), predictedOmega, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 0), p00, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 1), p01, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(1, 1), p11, 1e-12);

		VHAL_CHECK_EQ(filter.Update(ColumnVector<1, double>{{ measurement }}), ResultStatus::ok);
		VHAL_CHECK_NEAR(filter.Gain()(0, 0), gain0, 1e-12);
		VHAL_CHECK_NEAR(filter.Gain()(1, 0), gain1, 1e-12);
		VHAL_CHECK_NEAR(filter.State()(0, 0), predictedTheta + gain0 * residual, 1e-12);
		VHAL_CHECK_NEAR(filter.State()(1, 0), predictedOmega + gain1 * residual, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 0), p00 - gain0 * h * p00, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 1), p01 - gain0 * h * p01, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(1, 1), p11 - gain1 * h * p01, 1e-12);
	}

	// Reference 2: the Jacobians against a central difference of the model.
	{
		const double step = 1.0e-6;
		const ColumnVector<2, double> x{{ 0.7, -0.3 }};
		const ColumnVector<1, double> u{{ 0.2 }};
		const Matrix<2, 2, double> analytic = PendulumJacobian::Transition(x, u);

		for (std::size_t element = 0; element < 2; element++) {
			ColumnVector<2, double> plus = x;
			ColumnVector<2, double> minus = x;
			plus(element, 0) += step;
			minus(element, 0) -= step;
			const ColumnVector<2, double> plusNext = PendulumModel::Transition(plus, u);
			const ColumnVector<2, double> minusNext = PendulumModel::Transition(minus, u);
			const double thetaDerivative = (plusNext(0, 0) - minusNext(0, 0)) / (2.0 * step);
			const double omegaDerivative = (plusNext(1, 0) - minusNext(1, 0)) / (2.0 * step);
			VHAL_CHECK_NEAR(analytic(0, element), thetaDerivative, 1e-7);
			VHAL_CHECK_NEAR(analytic(1, element), omegaDerivative, 1e-7);
		}

		ColumnVector<2, double> plusOutput = x;
		ColumnVector<2, double> minusOutput = x;
		plusOutput(0, 0) += step;
		minusOutput(0, 0) -= step;
		const double outputDerivative = (PendulumModel::Output(plusOutput)(0, 0) - PendulumModel::Output(minusOutput)(0, 0)) / (2.0 * step);
		VHAL_CHECK_NEAR(PendulumJacobian::Output(x)(0, 0), outputDerivative, 1e-7);
	}

	// Reference 3: the linear model equals the linear Kalman filter bit for bit, over 20 ticks with a control input.
	{
		Linear extended;
		LinearKalman linear;
		extended.Reset(ColumnVector<2, double>{{ 0.0, 0.0 }}, Matrix<2, 2, double>{{ 1.0, 0.0, 0.0, 1.0 }});
		linear.Reset(ColumnVector<2, double>{{ 0.0, 0.0 }}, Matrix<2, 2, double>{{ 1.0, 0.0, 0.0, 1.0 }});

		for (int k = 1; k <= 20; ++k) {
			const double input = 0.1 * static_cast<double>(k);
			const double measurement = 0.5 * static_cast<double>(k) + 0.25;
			extended.Predict(ColumnVector<1, double>{{ input }});
			linear.Predict(ColumnVector<1, double>{{ input }});
			VHAL_CHECK_EQ(extended.Update(ColumnVector<1, double>{{ measurement }}), ResultStatus::ok);
			VHAL_CHECK_EQ(linear.Update(ColumnVector<1, double>{{ measurement }}), ResultStatus::ok);

			VHAL_CHECK(extended.State()(0, 0) == linear.State()(0, 0));
			VHAL_CHECK(extended.State()(1, 0) == linear.State()(1, 0));
			VHAL_CHECK(extended.Covariance()(0, 0) == linear.Covariance()(0, 0));
			VHAL_CHECK(extended.Covariance()(0, 1) == linear.Covariance()(0, 1));
			VHAL_CHECK(extended.Covariance()(1, 1) == linear.Covariance()(1, 1));
		}
	}

	// Reference 4: the Joseph form and the standard form agree on the pendulum over 200 ticks, within 1e-12.
	{
		Pendulum standard;
		PendulumJoseph joseph;
		const ColumnVector<2, double> initialState{{ 0.5, 0.0 }};
		const Matrix<2, 2, double> initialCovariance{{ 0.01, 0.0, 0.0, 0.01 }};
		standard.Reset(initialState, initialCovariance);
		joseph.Reset(initialState, initialCovariance);

		double truth = 0.8;
		double truthRate = 0.2;
		for (int k = 0; k < 200; ++k) {
			const ColumnVector<1, double> command{{ 0.05 * std::sin(0.1 * static_cast<double>(k)) }};
			standard.Predict(command);
			joseph.Predict(command);

			const double next = truth + pendulumStep * truthRate;
			truthRate = truthRate + pendulumStep * (-pendulumGravity * std::sin(truth) - pendulumDamping * truthRate + command(0, 0));
			truth = next;

			const ColumnVector<1, double> measurement{{ std::sin(truth) }};
			VHAL_CHECK_EQ(standard.Update(measurement), ResultStatus::ok);
			VHAL_CHECK_EQ(joseph.Update(measurement), ResultStatus::ok);
		}

		VHAL_CHECK_NEAR(joseph.State()(0, 0), standard.State()(0, 0), 1e-12);
		VHAL_CHECK_NEAR(joseph.State()(1, 0), standard.State()(1, 0), 1e-12);
		VHAL_CHECK_NEAR(joseph.Covariance()(0, 0), standard.Covariance()(0, 0), 1e-12);
		VHAL_CHECK_NEAR(joseph.Covariance()(0, 1), standard.Covariance()(0, 1), 1e-12);
		VHAL_CHECK_NEAR(joseph.Covariance()(1, 1), standard.Covariance()(1, 1), 1e-12);
	}

	return VhalCheck::Finish("TestExtendedKalman");
}
