// expect: constraints not satisfied
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>


// With Control configured, the time update takes the input: the call without one has no overload.
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 1.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.0, 0.0, 0.0, 0.0}})
		.Measurement(Matrix<1, 2, double>{{1.0, 0.0}}, 1.0)
		.Control(Matrix<2, 1, double>{{0.0, 1.0}});
}>;

int main() {
	Filter filter;
	filter.Predict();
	return 0;
}
