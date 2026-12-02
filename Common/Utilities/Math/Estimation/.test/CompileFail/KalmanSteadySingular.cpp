// expect: the innovation covariance of the steady gain is singular
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>


// The process noise is zero and so is the measurement noise, so the innovation covariance of the first pass is zero: the steady gain has
// no inverse, and the builder refuses the configuration at compile time.
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<1, 1, double>{{ 1.0 }})
		.Process(Matrix<1, 1, double>{{ 0.0 }})
		.Measurement(Matrix<1, 1, double>{{ 1.0 }}, 0.0)
		.SteadyState();
}>;


int main() {
	Filter filter;
	filter.Predict();
	return 0;
}
