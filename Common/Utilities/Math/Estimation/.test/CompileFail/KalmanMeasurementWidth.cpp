// expect: no matching function for call to 'Estimation::KalmanPlant<double, 2>::Measurement
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>


// The measurement matrix has the state's width: one row of three columns does not fit a two-state transition.
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 1.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.0, 0.0, 0.0, 0.0}})
		.Measurement(Matrix<1, 3, double>{{1.0, 0.0, 0.0}}, 1.0);
}>;

int main() {
	Filter filter;
	(void)filter;
	return 0;
}
