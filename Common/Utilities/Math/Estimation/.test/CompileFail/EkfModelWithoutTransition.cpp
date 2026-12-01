// expect: HasTransition<Mdl>
#include <Utilities/Math/Estimation/Kalman/ExtendedKalman.h>


// A model with h but no f: the builder refuses it, because the time update needs x~ = f(x^, u).
struct NoTransitionModel {
	static ColumnVector<1, double> Output(const ColumnVector<1, double>& x) {
		return x;
	}
};

struct NoTransitionJacobian {
	static Matrix<1, 1, double> Transition(const ColumnVector<1, double>&, const ColumnVector<1, double>&) {
		return Matrix<1, 1, double>{{ 1.0 }};
	}


	static Matrix<1, 1, double> Output(const ColumnVector<1, double>&) {
		return Matrix<1, 1, double>{{ 1.0 }};
	}
};

using Filter = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<double>()
		.Model<NoTransitionModel>()
		.Jacobian<NoTransitionJacobian>()
		.Process(Matrix<1, 1, double>{{ 1.0e-6 }})
		.Measurement(1.0e-4);
}>;

int main() {
	Filter filter;
	filter.Predict(ColumnVector<1, double>{{ 0.0 }});
	return 0;
}
