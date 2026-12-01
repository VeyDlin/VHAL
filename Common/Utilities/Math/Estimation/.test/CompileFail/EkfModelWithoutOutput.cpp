// expect: HasOutput<Mdl>
#include <Utilities/Math/Estimation/Kalman/ExtendedKalman.h>


// A model with f but no h: the builder refuses it, because the measurement update needs z~ = h(x~).
struct NoOutputModel {
	static ColumnVector<1, double> Transition(const ColumnVector<1, double>& x, const ColumnVector<1, double>& u) {
		return x + u;
	}
};

struct NoOutputJacobian {
	static Matrix<1, 1, double> Transition(const ColumnVector<1, double>&, const ColumnVector<1, double>&) {
		return Matrix<1, 1, double>{{ 1.0 }};
	}


	static Matrix<1, 1, double> Output(const ColumnVector<1, double>&) {
		return Matrix<1, 1, double>{{ 1.0 }};
	}
};

using Filter = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<double>()
		.Model<NoOutputModel>()
		.Jacobian<NoOutputJacobian>()
		.Process(Matrix<1, 1, double>{{ 1.0e-6 }})
		.Measurement(1.0e-4);
}>;

int main() {
	Filter filter;
	filter.Predict(ColumnVector<1, double>{{ 0.0 }});
	return 0;
}
