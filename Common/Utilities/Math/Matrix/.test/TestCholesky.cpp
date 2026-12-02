#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <limits>


// Host tests of CholeskyDecomposition: the 2x2 factor through its determinant and solution, the reading of the lower triangle only, the
// report for an indefinite matrix, a 6x6 tridiagonal system whose right-hand side is A times (1, 2, 3, 4, 5, 6), in double and float,
// and the factor and inverse as constant expressions.


namespace {


// The inverse of the 2x2 system of CheckTwoByTwo as a constant expression, through the status form of Factor: the Kalman builder computes
// its steady gain this way at compile time. A constant evaluation takes the software square root, which is within one ulp of the
// correctly rounded root, and the divisions are then within a few ulp of the exact entries: 0.375 and -0.25 are checked with 1e-12,
// far above that rounding and far below a wrong result.
constexpr Matrix<2, 2, double> ConstantInverse() {
	Matrix<2, 2, double> system;
	system(0, 0) = 4.0;
	system(0, 1) = 99.0;
	system(1, 0) = 2.0;
	system(1, 1) = 3.0;

	CholeskyDecomposition<2, double> decomposition;
	if (CholeskyDecomposition<2, double>::Factor(system, decomposition) != ResultStatus::ok) {
		return Matrix<2, 2, double>{};
	}

	return decomposition.Inverse();
}

static_assert(ConstantInverse()(0, 0) > 0.375 - 1e-12 && ConstantInverse()(0, 0) < 0.375 + 1e-12);
static_assert(ConstantInverse()(0, 1) > -0.25 - 1e-12 && ConstantInverse()(0, 1) < -0.25 + 1e-12);
static_assert(ConstantInverse()(1, 0) > -0.25 - 1e-12 && ConstantInverse()(1, 0) < -0.25 + 1e-12);
static_assert(ConstantInverse()(1, 1) > 0.5 - 1e-12 && ConstantInverse()(1, 1) < 0.5 + 1e-12);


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


// A NaN diagonal value is not positive, so the factor is refused, in float and in double. A NaN in the lower triangle reaches the second
// diagonal value through the first column and is refused the same way.
void CheckNaNIsSingular() {
	Matrix<2, 2, double> onDiagonal;
	onDiagonal(0, 0) = std::numeric_limits<double>::quiet_NaN();
	onDiagonal(1, 1) = 1.0;

	Result<CholeskyDecomposition<2, double>, ResultStatus> refusedDiagonal = CholeskyDecomposition<2, double>::Factor(onDiagonal);
	VHAL_CHECK(refusedDiagonal.IsErr());
	VHAL_CHECK(refusedDiagonal.Error() == ResultStatus::singular);

	Matrix<2, 2, double> lowerNaN;
	lowerNaN(0, 0) = 4.0;
	lowerNaN(1, 0) = std::numeric_limits<double>::quiet_NaN();
	lowerNaN(1, 1) = 3.0;

	Result<CholeskyDecomposition<2, double>, ResultStatus> refusedLower = CholeskyDecomposition<2, double>::Factor(lowerNaN);
	VHAL_CHECK(refusedLower.IsErr());
	VHAL_CHECK(refusedLower.Error() == ResultStatus::singular);

	Matrix<2, 2, float> singleOnDiagonal;
	singleOnDiagonal(0, 0) = std::numeric_limits<float>::quiet_NaN();
	singleOnDiagonal(1, 1) = 1.0f;

	Result<CholeskyDecomposition<2, float>, ResultStatus> singleRefused = CholeskyDecomposition<2, float>::Factor(singleOnDiagonal);
	VHAL_CHECK(singleRefused.IsErr());
	VHAL_CHECK(singleRefused.Error() == ResultStatus::singular);

	Matrix<2, 2, float> singleLower;
	singleLower(0, 0) = 4.0f;
	singleLower(1, 0) = std::numeric_limits<float>::quiet_NaN();
	singleLower(1, 1) = 3.0f;

	Result<CholeskyDecomposition<2, float>, ResultStatus> singleLowerRefused = CholeskyDecomposition<2, float>::Factor(singleLower);
	VHAL_CHECK(singleLowerRefused.IsErr());
	VHAL_CHECK(singleLowerRefused.Error() == ResultStatus::singular);
}


}


int main() {
	CheckTwoByTwo();
	CheckIndefinite();
	CheckSixBySix();
	CheckSixBySixFloat();
	CheckNaNIsSingular();
	return VhalCheck::Finish("Cholesky");
}
