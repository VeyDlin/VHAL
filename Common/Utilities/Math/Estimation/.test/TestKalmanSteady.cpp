#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>


// Checks of the steady-state gain. The gain is the limit of the recurrence of the filter: P- = F P F' + Q, S = H P- H' + R,
// K = P- H' S^-1, P = (I - K H) P- (Welch and Bishop, eqs 1.10, 1.11 and 1.13). The builder iterates it at compile time until the gain
// changes by less than the tolerance, relative to the larger of one and the gain's largest element. The iteration cap is a compile error.
//
// Reference 1, the scalar random walk (F = 1, H = 1, Q = q, R = r). The fixed point of P- = P- r / (P- + r) + q is the positive root of
// p^2 - q p - q r = 0, so p = (q + sqrt(q^2 + 4 q r)) / 2 is solved here in the test, and the steady gain is K = p / (p + r). The
// iteration stops when the gain changes by at most tol, and the recurrence contracts with factor lambda = r^2 / (p + r)^2 per step, so the
// gain is within tol lambda / (1 - lambda) of the limit. With tol = 1e-12 and q = 1e-4, r = 1: lambda = 0.9803, the error is at most
// 1e-12 * 50.5 = 5.1e-11, and K = 0.0099, so the relative bound is 5.2e-9. The test bound is 1e-8 relative. The q = 1, r = 1 case has
// lambda = 0.146 and a smaller error.
//
// Reference 2, a two-state position and velocity model (F = [1 0.01; 0 1], Q = diag(1e-6, 1e-4), H = [1 0], R = 0.01) run by the
// ordinary filter for 5000 ticks. The running gain is compared with the steady gain: after 5000 ticks the recurrence has contracted by
// far more than the 1e-9 bound, so the difference is the rounding of the iteration, which the test bounds at 1e-9 absolute.
//
// Reference 3: the cap. A recurrence that needs more than the cap is refused at compile time; the CompileFail folder holds that case.
namespace {


// The steady gain of the scalar random walk, from the closed form in the test.
double ScalarSteadyGain(double q, double r) {
	const double p = (q + std::sqrt(q * q + 4.0 * q * r)) / 2.0;
	return p / (p + r);
}


using WalkSmallQ = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<1, 1, double>{{ 1.0 }})
		.Process(Matrix<1, 1, double>{{ 1.0e-4 }})
		.Measurement(Matrix<1, 1, double>{{ 1.0 }}, 1.0)
		.SteadyState(1.0e-12);
}>;


using WalkUnitQ = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<1, 1, double>{{ 1.0 }})
		.Process(Matrix<1, 1, double>{{ 1.0 }})
		.Measurement(Matrix<1, 1, double>{{ 1.0 }}, 1.0)
		.SteadyState(1.0e-12);
}>;


// Storage. A steady filter keeps its state and its gain, and nothing else: the covariance and the noise matrices are not members of
// the steady filter, because its gain is a constant of the type and its noise cannot be set. The scalar filters hold two doubles, and
// the two-state filter holds four (two for the state, two for the gain).
using TwoStateSteady = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{ 1.0, 0.01, 0.0, 1.0 }})
		.Process(Matrix<2, 2, double>{{ 1.0e-6, 0.0, 0.0, 1.0e-4 }})
		.Measurement(Matrix<1, 2, double>{{ 1.0, 0.0 }}, 0.01)
		.SteadyState(1.0e-12);
}>;

static_assert(sizeof(WalkSmallQ) == 2 * sizeof(double), "a steady scalar filter stores its state and its gain only");
static_assert(sizeof(WalkUnitQ) == 2 * sizeof(double), "a steady scalar filter stores its state and its gain only");
static_assert(sizeof(TwoStateSteady) == 4 * sizeof(double), "a steady two-state filter stores its state and its gain only");


}


int main() {
	// Reference 1: the compile-time gain of the random walk against the closed form.
	{
		VHAL_CHECK_NEAR(WalkSmallQ::SteadyGainValue()(0, 0), ScalarSteadyGain(1.0e-4, 1.0), 1.0e-8 * ScalarSteadyGain(1.0e-4, 1.0));
		VHAL_CHECK_NEAR(WalkUnitQ::SteadyGainValue()(0, 0), ScalarSteadyGain(1.0, 1.0), 1.0e-8 * ScalarSteadyGain(1.0, 1.0));
	}

	// Reference 2: the two-state model. The running filter is iterated for 5000 ticks from the process noise, and its gain is compared
	// with the steady gain. The measurement is 0.0, which leaves the gain unchanged.
	{
		using Running = Estimation::Kalman<+[] {
			return Estimation::KalmanBuilder<double>()
				.Transition(Matrix<2, 2, double>{{ 1.0, 0.01, 0.0, 1.0 }})
				.Process(Matrix<2, 2, double>{{ 1.0e-6, 0.0, 0.0, 1.0e-4 }})
				.Measurement(Matrix<1, 2, double>{{ 1.0, 0.0 }}, 0.01);
		}>;

		using Steady = Estimation::Kalman<+[] {
			return Estimation::KalmanBuilder<double>()
				.Transition(Matrix<2, 2, double>{{ 1.0, 0.01, 0.0, 1.0 }})
				.Process(Matrix<2, 2, double>{{ 1.0e-6, 0.0, 0.0, 1.0e-4 }})
				.Measurement(Matrix<1, 2, double>{{ 1.0, 0.0 }}, 0.01)
				.SteadyState(1.0e-12);
		}>;

		Running running;
		running.Reset();
		for (int tick = 0; tick < 5000; tick++) {
			running.Predict();
			running.Update(0.0);
		}

		const Matrix<2, 1, double> limit = Steady::SteadyGainValue();
		VHAL_CHECK_NEAR(running.Gain()(0, 0), limit(0, 0), 1.0e-9);
		VHAL_CHECK_NEAR(running.Gain()(1, 0), limit(1, 0), 1.0e-9);
	}

	return VhalCheck::Finish("TestKalmanSteady");
}
