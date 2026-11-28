#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>


// Host tests of CholeskyDecomposition: the 2x2 factor through its determinant and solution, the reading of the lower triangle only, the
// report for an indefinite matrix, and a 6x6 tridiagonal system whose right-hand side is A times (1, 2, 3, 4, 5, 6), in double and float.


namespace {


// [[4, 2], [2, 3]] has the determinant 8, and A (1, 1) = (6, 5). Its inverse is [[3, -2], [-2, 4]] / 8. The upper element is set to 99:
// only the lower triangle is read, so the result is the same.
void CheckTwoByTwo() {
	Matrix<2, 2, double> system;
	system(0, 0) = 4.0;
	system(0, 1) = 99.0;
	system(1, 0) = 2.0;
	system(1, 1) = 3.0;

	Result<CholeskyDecomposition<2, double>, ResultStatus> factored = CholeskyDecomposition<2, double>::Factor(system);
	VHAL_CHECK(factored.IsOk());
	VHAL_CHECK_NEAR(factored.Value().Determinant(), 8.0, 1e-12);

	ColumnVector<2, double> rhs;
	rhs.elements[0] = 6.0;
	rhs.elements[1] = 5.0;
	ColumnVector<2, double> solution = factored.Value().Solve(rhs);
	VHAL_CHECK_NEAR(solution.elements[0], 1.0, 1e-12);
	VHAL_CHECK_NEAR(solution.elements[1], 1.0, 1e-12);

	Matrix<2, 2, double> inverse = factored.Value().Inverse();
	VHAL_CHECK_NEAR(inverse(0, 0), 0.375, 1e-12);
	VHAL_CHECK_NEAR(inverse(0, 1), -0.25, 1e-12);
	VHAL_CHECK_NEAR(inverse(1, 0), -0.25, 1e-12);
	VHAL_CHECK_NEAR(inverse(1, 1), 0.5, 1e-12);
}


// [[1, 2], [2, 1]] is symmetric and indefinite: the second diagonal value after the first column is 1 - 4 = -3, which is not positive.
void CheckIndefinite() {
	Matrix<2, 2, double> system;
	system(0, 0) = 1.0;
	system(0, 1) = 2.0;
	system(1, 0) = 2.0;
	system(1, 1) = 1.0;

	Result<CholeskyDecomposition<2, double>, ResultStatus> factored = CholeskyDecomposition<2, double>::Factor(system);
	VHAL_CHECK(factored.IsErr());
	VHAL_CHECK(factored.Error() == ResultStatus::singular);
}


// The tridiagonal matrix with 2 on the diagonal and -1 beside it is symmetric positive definite. With x = (1, 2, 3, 4, 5, 6), the right-hand
// side is A x = (0, 0, 0, 0, 0, 7).
Matrix<6, 6, double> Laplacian6() {
	Matrix<6, 6, double> system;
	for (std::size_t index = 0; index < 6; index++) {
		system(index, index) = 2.0;
		if (index + 1 < 6) {
			system(index + 1, index) = -1.0;
			system(index, index + 1) = -1.0;
		}
	}

	return system;
}


void CheckSixBySix() {
	Matrix<6, 6, double> system = Laplacian6();
	ColumnVector<6, double> rhs = ColumnVector<6, double>::Zero();
	rhs.elements[5] = 7.0;

	Result<CholeskyDecomposition<6, double>, ResultStatus> factored = CholeskyDecomposition<6, double>::Factor(system);
	VHAL_CHECK(factored.IsOk());

	ColumnVector<6, double> solution = factored.Value().Solve(rhs);
	for (std::size_t index = 0; index < 6; index++) {
		VHAL_CHECK_NEAR(solution.elements[index], static_cast<double>(index + 1), 1e-12);
	}

	// The determinant of the n by n tridiagonal matrix with 2 and -1 is n + 1, here 7.
	VHAL_CHECK_NEAR(factored.Value().Determinant(), 7.0, 1e-10);

	Matrix<6, 6, double> product = system * factored.Value().Inverse();
	for (std::size_t row = 0; row < 6; row++) {
		for (std::size_t column = 0; column < 6; column++) {
			double expected = row == column ? 1.0 : 0.0;
			VHAL_CHECK_NEAR(product(row, column), expected, 1e-12);
		}
	}
}


void CheckSixBySixFloat() {
	Matrix<6, 6, float> system;
	Matrix<6, 6, double> source = Laplacian6();
	for (std::size_t index = 0; index < 36; index++) {
		system.elements[index] = static_cast<float>(source.elements[index]);
	}

	ColumnVector<6, float> rhs = ColumnVector<6, float>::Zero();
	rhs.elements[5] = 7.0f;

	Result<CholeskyDecomposition<6, float>, ResultStatus> factored = CholeskyDecomposition<6, float>::Factor(system);
	VHAL_CHECK(factored.IsOk());

	ColumnVector<6, float> solution = factored.Value().Solve(rhs);
	for (std::size_t index = 0; index < 6; index++) {
		VHAL_CHECK_NEAR(solution.elements[index], static_cast<double>(index + 1), 1e-5);
	}
}


}


int main() {
	CheckTwoByTwo();
	CheckIndefinite();
	CheckSixBySix();
	CheckSixBySixFloat();
	return VhalCheck::Finish("Cholesky");
}
