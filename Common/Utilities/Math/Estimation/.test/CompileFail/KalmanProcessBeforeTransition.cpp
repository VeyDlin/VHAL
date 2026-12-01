// expect: has no member named 'Process'
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>


// The process noise takes its size from the transition, so it cannot be given before the transition.
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Process(Matrix<2, 2, double>{{0.0, 0.0, 0.0, 0.0}})
		.Transition(Matrix<2, 2, double>{{1.0, 1.0, 0.0, 1.0}})
		.Measurement(Matrix<1, 2, double>{{1.0, 0.0}}, 1.0);
}>;

int main() {
	Filter filter;
	(void)filter;
	return 0;
}
