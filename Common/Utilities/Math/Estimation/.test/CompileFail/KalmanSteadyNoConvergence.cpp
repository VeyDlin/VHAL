// expect: the steady gain does not converge within the iteration cap
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>


// The random walk with q = 1e-8 and r = 1 has a steady prior covariance of 1e-4, so the recurrence contracts by about 0.9998 per pass.
// After the 10000 passes of the cap the gain still changes by about 0.13 of its first change, which is far above 1e-12, so the builder
// refuses the configuration at compile time.
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<1, 1, double>{{ 1.0 }})
		.Process(Matrix<1, 1, double>{{ 1.0e-8 }})
		.Measurement(Matrix<1, 1, double>{{ 1.0 }}, 1.0)
		.SteadyState(1.0e-12);
}>;

int main() {
	Filter filter;
	filter.Predict();
	return 0;
}
