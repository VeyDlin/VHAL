// expect: the Jacobian's Transition is not the N by N matrix of the model
#include <Utilities/Math/Estimation/Kalman/ExtendedKalman.h>


// The model has two states, and the Jacobian returns a one-by-one F: the builder refuses the pair, because F must be N by N.
struct TwoStateModel {
	static ColumnVector<2, double> Transition(const ColumnVector<2, double>& x, const ColumnVector<1, double>&) {
		return x;
	}


	static ColumnVector<1, double> Output(const ColumnVector<2, double>& x) {
		return ColumnVector<1, double>{{ x(0, 0) }};
	}
};

struct WrongSizeJacobian {
	static Matrix<1, 1, double> Transition(const ColumnVector<2, double>&, const ColumnVector<1, double>&) {
		return Matrix<1, 1, double>{{ 1.0 }};
	}


	static Matrix<1, 2, double> Output(const ColumnVector<2, double>&) {
		return Matrix<1, 2, double>{{ 1.0, 0.0 }};
	}
};

using Filter = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<double>()
		.Model<TwoStateModel>()
		.Jacobian<WrongSizeJacobian>()
		.Process(Matrix<2, 2, double>{{ 1.0e-6, 0.0, 0.0, 1.0e-6 }})
		.Measurement(1.0e-4);
}>;

int main() {
	Filter filter;
	filter.Predict(ColumnVector<1, double>{{ 0.0 }});
	return 0;
}
