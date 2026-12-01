// expect: candidate expects 0 arguments, 1 provided
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>


// The control input is a module: a filter without Control has no Predict that takes an input.
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<double>()
		.Transition(Matrix<2, 2, double>{{1.0, 1.0, 0.0, 1.0}})
		.Process(Matrix<2, 2, double>{{0.0, 0.0, 0.0, 0.0}})
		.Measurement(Matrix<1, 2, double>{{1.0, 0.0}}, 1.0);
}>;

int main() {
	Filter filter;
	filter.Predict(ColumnVector<1, double>{{2.0}});
	return 0;
}
