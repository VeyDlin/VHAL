#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>
#include <Utilities/Math/Filter/KalmanFilter.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// The bounds of this test are derived before the run. The references are the Welch and Bishop equations of the filter: the time update
// x- = F x + B u and P- = F P F' + Q (their eqs 1.9 and 1.10), the gain K = P- H' (H P- H' + R)^-1 (eq 1.11), the update
// x = x- + K (z - H x-) (eq 1.12) and P = (I - K H) P- (eq 1.13). Source: Welch and Bishop, "An Introduction to the Kalman Filter",
// UNC TR 95-041 (updated 2004).
//
// Reference 1: one step, two states, one measurement. F = [[1, 1], [0, 1]], Q = 0, H = [1, 0], R = 1, P0 = I, x0 = 0, z = 1. Then
//
//     P- = F F' = [[2, 1], [1, 1]],   S = H P- H' + R = 3,   K = (2/3, 1/3),
//     x = K z = (2/3, 1/3),           P = P- - K H P- = [[2/3, 1/3], [1/3, 2/3]].
//
// Each value is a rational number computed in at most a few operations, so the double bound is 1e-12, against roundings of about 1e-16.
// The float form (same numbers) is bounded by 1e-5: about ten operations on values below 4, each with a rounding of at most half an ulp
// (2.4e-7), so the error stays near 1e-6 and the bound is about ten times that.
//
// Control: the same step with B = (0, 1)' and u = 2 gives x- = (0, 2) and x = (2/3, 7/3). The covariance does not change: the control
// does not enter P.
//
// Reference 2 (scalar equivalence): the one-state matrix filter in float reproduces Filter/KalmanFilter.h bit for bit. The scalar class
// takes its first measurement as the state with the covariance R / H^2. The matrix filter is reset to the same state and covariance, and
// every later tick uses the same operations in the same order (a product with a one-element sum, the same reciprocal of S), so the
// results are equal with ==.
//
// Reference 3 (steady state): the scalar random walk, F = 1, Q = q = 0.5, H = 1, R = r = 2. The a priori covariance satisfies
// P- = P- r / (P- + r) + q, so P- = (q + sqrt(q^2 + 4 q r)) / 2 = 1.280776 and the steady gain is K = P- / (P- + r) = 0.390388. The
// contraction of the recurrence at this point is r / (P- + r)^2 = 0.186 per tick, so 200 ticks reduce the start error by 1e-146: the
// bound is 1e-6 relative, which is looser than the double rounding. The swapped values (Q = 2, R = 0.5) give K = 0.828 and must
// differ from the first by more than 0.1, so the reference detects a swap.
//
// Reference 4 (two measurements, Cholesky path): F = I, Q = diag(0.5, 0.25), H = I, R = diag(1, 0.5), P0 = diag(1, 2), x0 = 0, z = (1, 1).
// Then P- = diag(1.5, 2.25), S = P- + R = diag(2.5, 2.75), K = diag(1.5 / 2.5, 2.25 / 2.75), x = K z and P = diag(1.5 (1 - 0.6),
// 2.25 (1 - 2.25 / 2.75)) = diag(0.6, 0.4090909). The bound is 1e-12, as for reference 1.
//
// Reference 5 (Joseph form): the covariance P = (I - K H) P- (I - K H)' + K R K' (eq. 5c of arXiv:1702.08061, citing Bucy and Joseph
// 1968). With the optimal gain it equals the standard update (eq. 1.13): reference 1 and reference 4 give the same closed forms, within
// 1e-12 in double, which is the rounding of the few products of the update.
//
// Refusals: a measurement noise of zero or less is invalidParameter, NaN is outOfRange, and a refused value keeps the old one. A
// process noise that is not symmetric, or has a negative diagonal, is invalidParameter; NaN is outOfRange.


namespace {


// Reference 1 and the control case: F = [[1, 1], [0, 1]], H = [1, 0], R = 1, Q = 0.
using ConstantVelocity = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 1.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.0, 0.0, 0.0, 0.0}})
		.Measurement(Matrix<1, 2, double>{{1.0, 0.0}}, 1.0);
}>;

using ConstantVelocityControl = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 1.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.0, 0.0, 0.0, 0.0}})
		.Measurement(Matrix<1, 2, double>{{1.0, 0.0}}, 1.0)
		.Control(Matrix<2, 1, double>{{0.0, 1.0}});
}>;

using ConstantVelocityFloat = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 1.0f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{0.0f, 0.0f, 0.0f, 0.0f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 1.0f);
}>;

// Reference 2: the one-state filter, with the constants a = 0.9, q = 0.01, h = 2, r = 0.1.
using OneState = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<1, 1, float>{{0.9f}})
		.Process(Matrix<1, 1, float>{{0.01f}})
		.Measurement(Matrix<1, 1, float>{{2.0f}}, 0.1f);
}>;

// Reference 1 with the Joseph covariance update.
using ConstantVelocityJoseph = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 1.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.0, 0.0, 0.0, 0.0}})
		.Measurement(Matrix<1, 2, double>{{1.0, 0.0}}, 1.0)
		.JosephForm();
}>;

// Reference 4 with the Joseph covariance update.
using TwoMeasurementsJoseph = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.5, 0.0, 0.0, 0.25}})
		.Measurement(Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 0.5}})
		.JosephForm();
}>;

// Reference 3: the scalar random walk, F = 1, Q = 0.5, H = 1, R = 2.
using RandomWalk = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<1, 1, double>{{1.0}})
		.Process(Matrix<1, 1, double>{{0.5}})
		.Measurement(Matrix<1, 1, double>{{1.0}}, 2.0);
}>;

// Reference 4: two states, two measurements, the matrix inverse by Cholesky.
using TwoMeasurements = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.5, 0.0, 0.0, 0.25}})
		.Measurement(Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 0.5}});
}>;


}


int main() {
	// Reference 1, double: one step.
	{
		ConstantVelocity filter;
		filter.Reset(ColumnVector<2, double>{{0.0, 0.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}});
		filter.Predict();
		VHAL_CHECK_EQ(filter.Update(1.0), ResultStatus::ok);

		VHAL_CHECK_NEAR(filter.State()(0, 0), 2.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.State()(1, 0), 1.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Gain()(0, 0), 2.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Gain()(1, 0), 1.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 0), 2.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 1), 1.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(1, 0), 1.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(1, 1), 2.0 / 3.0, 1e-12);
	}

	// Reference 1 with the control input: x- = (0, 2), so x = (2/3, 7/3), and the covariance is unchanged.
	{
		ConstantVelocityControl filter;
		filter.Reset(ColumnVector<2, double>{{0.0, 0.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}});
		filter.Predict(ColumnVector<1, double>{{2.0}});
		VHAL_CHECK_EQ(filter.Update(1.0), ResultStatus::ok);

		VHAL_CHECK_NEAR(filter.State()(0, 0), 2.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.State()(1, 0), 7.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 0), 2.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 1), 1.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(1, 1), 2.0 / 3.0, 1e-12);
	}

	// Reference 1, float: the same step within the float bound.
	{
		ConstantVelocityFloat filter;
		filter.Reset(ColumnVector<2, float>{{0.0f, 0.0f}}, Matrix<2, 2, float>{{1.0f, 0.0f, 0.0f, 1.0f}});
		filter.Predict();
		VHAL_CHECK_EQ(filter.Update(1.0f), ResultStatus::ok);

		VHAL_CHECK_NEAR(static_cast<double>(filter.State()(0, 0)), 2.0 / 3.0, 1e-5);
		VHAL_CHECK_NEAR(static_cast<double>(filter.State()(1, 0)), 1.0 / 3.0, 1e-5);
		VHAL_CHECK_NEAR(static_cast<double>(filter.Covariance()(0, 0)), 2.0 / 3.0, 1e-5);
		VHAL_CHECK_NEAR(static_cast<double>(filter.Covariance()(0, 1)), 1.0 / 3.0, 1e-5);
	}

	// Reference 2: the scalar class and the one-state matrix filter, float, equal bit for bit over 50 ticks.
	{
		const float a = 0.9f;
		const float q = 0.01f;
		const float h = 2.0f;
		const float r = 0.1f;

		KalmanFilter<float> scalar(q, r, a, 0.0f, h);
		const float first = 0.5f;
		const float firstEstimate = scalar.Filter(first, 0.0f);

		OneState filter;
		const float inverseH = 1.0f / h;
		const float initialCovariance = inverseH * r * inverseH;
		filter.Reset(ColumnVector<1, float>{{inverseH * first}}, Matrix<1, 1, float>{{initialCovariance}});
		VHAL_CHECK(filter.State()(0, 0) == firstEstimate);

		for (int k = 1; k <= 50; ++k) {
			const float measurement = 0.5f + 0.01f * static_cast<float>(k);
			const float expected = scalar.Filter(measurement, 0.0f);
			filter.Predict();
			filter.Update(measurement);
			VHAL_CHECK(filter.State()(0, 0) == expected);
		}
	}

	// Reference 3: the steady gain and covariance of the random walk, after 200 ticks.
	{
		const double q = 0.5;
		const double r = 2.0;
		const double priorCovariance = (q + std::sqrt(q * q + 4.0 * q * r)) / 2.0;
		const double steadyGain = priorCovariance / (priorCovariance + r);
		const double posteriorCovariance = priorCovariance * r / (priorCovariance + r);

		// The swapped values must give a different gain, so the reference detects a swap.
		const double swappedPrior = (r + std::sqrt(r * r + 4.0 * r * q)) / 2.0;
		const double swappedGain = swappedPrior / (swappedPrior + q);
		VHAL_CHECK(std::abs(swappedGain - steadyGain) > 0.1);

		RandomWalk filter;
		filter.Reset(ColumnVector<1, double>{{0.0}}, Matrix<1, 1, double>{{0.0}});
		for (int k = 0; k < 200; ++k) {
			filter.Predict();
			filter.Update(0.0);
		}

		VHAL_CHECK_NEAR(filter.Gain()(0, 0), steadyGain, 1e-6 * steadyGain);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 0), posteriorCovariance, 1e-6 * posteriorCovariance);
	}

	// Reference 4: two measurements, the innovation covariance inverted by Cholesky.
	{
		TwoMeasurements filter;
		filter.Reset(ColumnVector<2, double>{{0.0, 0.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 2.0}});
		filter.Predict();
		VHAL_CHECK_EQ(filter.Update(ColumnVector<2, double>{{1.0, 1.0}}), ResultStatus::ok);

		const double gainFirst = 1.5 / 2.5;
		const double gainSecond = 2.25 / 2.75;
		VHAL_CHECK_NEAR(filter.Gain()(0, 0), gainFirst, 1e-12);
		VHAL_CHECK_NEAR(filter.Gain()(1, 1), gainSecond, 1e-12);
		VHAL_CHECK_NEAR(filter.State()(0, 0), gainFirst, 1e-12);
		VHAL_CHECK_NEAR(filter.State()(1, 0), gainSecond, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 0), 1.5 * (1.0 - gainFirst), 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(1, 1), 2.25 * (1.0 - gainSecond), 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 1), 0.0, 1e-12);
	}

	// Reference 5: the Joseph update gives the closed forms of references 1 and 4.
	{
		ConstantVelocityJoseph filter;
		filter.Reset(ColumnVector<2, double>{{0.0, 0.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}});
		filter.Predict();
		VHAL_CHECK_EQ(filter.Update(1.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(filter.State()(0, 0), 2.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 0), 2.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(0, 1), 1.0 / 3.0, 1e-12);
		VHAL_CHECK_NEAR(filter.Covariance()(1, 1), 2.0 / 3.0, 1e-12);

		TwoMeasurementsJoseph pair;
		pair.Reset(ColumnVector<2, double>{{0.0, 0.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 2.0}});
		pair.Predict();
		VHAL_CHECK_EQ(pair.Update(ColumnVector<2, double>{{1.0, 1.0}}), ResultStatus::ok);
		VHAL_CHECK_NEAR(pair.Covariance()(0, 0), 1.5 * (1.0 - 1.5 / 2.5), 1e-12);
		VHAL_CHECK_NEAR(pair.Covariance()(1, 1), 2.25 * (1.0 - 2.25 / 2.75), 1e-12);
		VHAL_CHECK_NEAR(pair.Covariance()(0, 1), 0.0, 1e-12);
	}

	// Refusals: the old values are kept.
	{
		ConstantVelocity filter;
		VHAL_CHECK_EQ(filter.SetMeasurementNoise(0.0), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetMeasurementNoise(-1.0), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetMeasurementNoise(std::nan("")), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(filter.MeasurementNoise()(0, 0), 1.0, 0.0);

		VHAL_CHECK_EQ(filter.SetMeasurementNoise(2.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(filter.MeasurementNoise()(0, 0), 2.0, 0.0);

		VHAL_CHECK_EQ(filter.SetProcessNoise(Matrix<2, 2, double>{{1.0, 0.5, 0.0, 1.0}}), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetProcessNoise(Matrix<2, 2, double>{{-1.0, 0.0, 0.0, 1.0}}), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(filter.SetProcessNoise(Matrix<2, 2, double>{{std::nan(""), 0.0, 0.0, 1.0}}), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(filter.ProcessNoise()(0, 1), 0.0, 0.0);
		VHAL_CHECK_NEAR(filter.ProcessNoise()(0, 0), 0.0, 0.0);
	}

	return VhalCheck::Finish("TestKalman");
}
