#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Lu.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>


// The examples of the matrix wiki pages, compiled and run. Each example is the code of its page, and the values the page states are checked.


namespace {


template<MatrixScalar T>
T Twice(T value) {
	return value + value;
}


// Matrix.md: the members and the operations of Matrix.
void ExampleMatrix() {
	Matrix<2, 2, float> gain;
	gain.elements[0] = 1.0f;
	VHAL_CHECK_NEAR(gain.elements[0], 1.0, 1e-6);

	Matrix<3, 3, float> none = Matrix<3, 3, float>::Zero();
	VHAL_CHECK_NEAR(none(2, 2), 0.0, 1e-6);

	Matrix<3, 3, double> identity = Matrix<3, 3, double>::Identity();
	VHAL_CHECK_NEAR(identity(1, 1), 1.0, 1e-12);

	Matrix<2, 3, float> sample;
	sample(1, 2) = 6.0f;
	float corner = sample(1, 2);
	VHAL_CHECK_NEAR(corner, 6.0, 1e-6);

	Matrix<3, 2, float> flipped = sample.Transposed();
	VHAL_CHECK_NEAR(flipped(2, 1), 6.0, 1e-6);

	Matrix<3, 3, double> sum = Matrix<3, 3, double>::Identity() + Matrix<3, 3, double>::Identity();
	Matrix<3, 3, double> difference = sum - Matrix<3, 3, double>::Identity();
	VHAL_CHECK_NEAR(difference(0, 0), 1.0, 1e-12);

	Matrix<3, 3, float> half = Matrix<3, 3, float>::Identity() * 0.5f;
	VHAL_CHECK_NEAR(half(2, 2), 0.5, 1e-6);

	Matrix<3, 2, float> a;
	Matrix<2, 4, float> b;
	Matrix<3, 4, float> c = a * b;
	Matrix<2, 3, float> t = a.Transposed();
	Matrix<3, 3, float> s = a * t + Matrix<3, 3, float>::Identity() * 0.5f;
	float value = s(1, 2);
	VHAL_CHECK_NEAR(value, 0.0, 1e-6);
	VHAL_CHECK_NEAR(c(0, 0), 0.0, 1e-6);

	ColumnVector<3, double> force;
	force.elements[0] = 1.0;
	force.elements[2] = -0.5;
	ColumnVector<3, double> zero = ColumnVector<3, double>::Zero();
	Matrix<3, 3, double> outer = force * force.Transposed();
	VHAL_CHECK_NEAR(outer(2, 2), 0.25, 1e-12);
	VHAL_CHECK_NEAR(zero.elements[1], 0.0, 1e-12);

	VHAL_CHECK_NEAR(Twice(1.5f), 3.0, 1e-6);
	VHAL_CHECK_NEAR(Twice(1.5), 3.0, 1e-12);
}


// Lu.md: Factor, Solve, Inverse, Determinant, and the row exchange example.
ResultStatus FactorOrError() {
	Matrix<3, 3, float> system;
	Result<LuDecomposition<3, float>, ResultStatus> factored = LuDecomposition<3, float>::Factor(system);
	if (factored.IsErr()) {
		return factored.Error();
	}

	return ResultStatus::ok;
}


void ExampleLu() {
	VHAL_CHECK(FactorOrError() == ResultStatus::singular);

	Matrix<2, 2, double> nearly;
	nearly(0, 0) = 1.0;
	nearly(0, 1) = 1.0;
	nearly(1, 0) = 1.0;
	nearly(1, 1) = 1.0 + 1e-9;
	Result<LuDecomposition<2, double>, ResultStatus> strict = LuDecomposition<2, double>::Factor(nearly, 1e7);
	bool refused = strict.IsErr();
	VHAL_CHECK(refused);

	Matrix<3, 3, double> system;
	system(0, 0) = 2.0;
	system(0, 1) = 1.0;
	system(0, 2) = -1.0;
	system(1, 0) = -3.0;
	system(1, 1) = -1.0;
	system(1, 2) = 2.0;
	system(2, 0) = -2.0;
	system(2, 1) = 1.0;
	system(2, 2) = 2.0;
	ColumnVector<3, double> rhs;
	rhs.elements[0] = 8.0;
	rhs.elements[1] = -11.0;
	rhs.elements[2] = -3.0;

	Result<LuDecomposition<3, double>, ResultStatus> factored = LuDecomposition<3, double>::Factor(system);
	ColumnVector<3, double> solution = factored.Value().Solve(rhs);
	VHAL_CHECK_NEAR(solution.elements[0], 2.0, 1e-12);
	VHAL_CHECK_NEAR(solution.elements[1], 3.0, 1e-12);
	VHAL_CHECK_NEAR(solution.elements[2], -1.0, 1e-12);

	Matrix<3, 3, double> inverse = factored.Value().Inverse();
	VHAL_CHECK_NEAR(inverse(0, 0) * system(0, 0) + inverse(0, 1) * system(1, 0) + inverse(0, 2) * system(2, 0), 1.0, 1e-12);

	double determinant = factored.Value().Determinant();
	VHAL_CHECK_NEAR(determinant, -1.0, 1e-12);

	Matrix<2, 2, double> swap;
	swap(0, 1) = 1.0;
	swap(1, 0) = 1.0;
	Result<LuDecomposition<2, double>, ResultStatus> exchanged = LuDecomposition<2, double>::Factor(swap);
	double sign = exchanged.Value().Determinant();
	VHAL_CHECK_NEAR(sign, -1.0, 1e-12);
	ColumnVector<2, double> pair;
	pair.elements[0] = 2.0;
	pair.elements[1] = 3.0;
	ColumnVector<2, double> answer = exchanged.Value().Solve(pair);
	VHAL_CHECK_NEAR(answer.elements[0], 3.0, 1e-12);
	VHAL_CHECK_NEAR(answer.elements[1], 2.0, 1e-12);
}


// Cholesky.md: Factor, Solve, Inverse, Determinant, and the rejected matrix.
void ExampleCholesky() {
	Matrix<2, 2, double> system;
	system(0, 0) = 4.0;
	system(0, 1) = 99.0;
	system(1, 0) = 2.0;
	system(1, 1) = 3.0;
	Result<CholeskyDecomposition<2, double>, ResultStatus> factored = CholeskyDecomposition<2, double>::Factor(system);
	VHAL_CHECK(factored.IsOk());

	ColumnVector<2, double> rhs;
	rhs.elements[0] = 6.0;
	rhs.elements[1] = 5.0;
	ColumnVector<2, double> solution = factored.Value().Solve(rhs);
	VHAL_CHECK_NEAR(solution.elements[0], 1.0, 1e-12);
	VHAL_CHECK_NEAR(solution.elements[1], 1.0, 1e-12);

	Matrix<2, 2, double> inverse = factored.Value().Inverse();
	VHAL_CHECK_NEAR(inverse(0, 0), 0.375, 1e-12);
	VHAL_CHECK_NEAR(inverse(1, 0), -0.25, 1e-12);

	double determinant = factored.Value().Determinant();
	VHAL_CHECK_NEAR(determinant, 8.0, 1e-12);

	Matrix<2, 2, double> indefinite;
	indefinite(0, 0) = 1.0;
	indefinite(0, 1) = 2.0;
	indefinite(1, 0) = 2.0;
	indefinite(1, 1) = 1.0;
	Result<CholeskyDecomposition<2, double>, ResultStatus> refused = CholeskyDecomposition<2, double>::Factor(indefinite);
	bool isSingular = refused.IsErr() && refused.Error() == ResultStatus::singular;
	VHAL_CHECK(isSingular);
}


}


int main() {
	ExampleMatrix();
	ExampleLu();
	ExampleCholesky();
	return VhalCheck::Finish("MatrixWikiExamples");
}
