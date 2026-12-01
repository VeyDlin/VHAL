// expect: measurementSize == 1
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>


// A filter with two measurements takes a vector of two; the one-number update exists only for a single measurement.
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.5, 0.0, 0.0, 0.25}})
		.Measurement(Matrix<2, 2, double>{{1.0, 0.0, 0.0, 1.0}}, Matrix<2, 2, double>{{1.0, 0.0, 0.0, 0.5}});
}>;

int main() {
	Filter filter;
	filter.Update(1.0);
	return 0;
}
