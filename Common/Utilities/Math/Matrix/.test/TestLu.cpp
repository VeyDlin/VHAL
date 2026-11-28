#include <Utilities/Math/Matrix/Lu.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <limits>


// Host tests of LuDecomposition: the classic 3x3 system with its hand-computed solution and determinant, a matrix that needs a row
// exchange, the singular report of an exactly singular matrix, a nearly singular matrix that is factored by default and reported
// singular with a larger tolerance, and the inverse against the identity, in float and double. Also the verdict at two scales, the
// rank-deficient matrix reported singular, and a NaN pivot reported singular.


namespace {


// 2x + y - z = 8, -3x - y + 2z = -11, -2x + y + 2z = -3 has the solution (2, 3, -1); the determinant of the matrix is -1.
Matrix<3, 3, double> ClassicMatrix() {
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
	return system;
}


ColumnVector<3, double> ClassicRhs() {
	ColumnVector<3, double> rhs;
	rhs.elements[0] = 8.0;
	rhs.elements[1] = -11.0;
	rhs.elements[2] = -3.0;
	return rhs;
}


void CheckClassicSystem() {
	Result<LuDecomposition<3, double>, ResultStatus> factored = LuDecomposition<3, double>::Factor(ClassicMatrix());
	VHAL_CHECK(factored.IsOk());

	ColumnVector<3, double> solution = factored.Value().Solve(ClassicRhs());
	VHAL_CHECK_NEAR(solution.elements[0], 2.0, 1e-12);
	VHAL_CHECK_NEAR(solution.elements[1], 3.0, 1e-12);
	VHAL_CHECK_NEAR(solution.elements[2], -1.0, 1e-12);

	VHAL_CHECK_NEAR(factored.Value().Determinant(), -1.0, 1e-12);
}


// The same system in float: the solution is within the single-precision tolerance.
void CheckClassicSystemFloat() {
	Matrix<3, 3, float> system;
	ColumnVector<3, float> rhs;
	Matrix<3, 3, double> source = ClassicMatrix();
	ColumnVector<3, double> sourceRhs = ClassicRhs();
	for (std::size_t index = 0; index < 9; index++) {
		system.elements[index] = static_cast<float>(source.elements[index]);
	}

	for (std::size_t index = 0; index < 3; index++) {
		rhs.elements[index] = static_cast<float>(sourceRhs.elements[index]);
	}

	Result<LuDecomposition<3, float>, ResultStatus> factored = LuDecomposition<3, float>::Factor(system);
	VHAL_CHECK(factored.IsOk());

	ColumnVector<3, float> solution = factored.Value().Solve(rhs);
	VHAL_CHECK_NEAR(solution.elements[0], 2.0, 1e-5);
	VHAL_CHECK_NEAR(solution.elements[1], 3.0, 1e-5);
	VHAL_CHECK_NEAR(solution.elements[2], -1.0, 1e-5);
}


// [[0, 1], [1, 0]] has a zero first pivot, so the rows are exchanged. Its determinant is -1, and the solution of
// 0x + y = 2, x + 0y = 3 is (3, 2).
void CheckRowExchange() {
	Matrix<2, 2, double> swap;
	swap(0, 1) = 1.0;
	swap(1, 0) = 1.0;

	Result<LuDecomposition<2, double>, ResultStatus> factored = LuDecomposition<2, double>::Factor(swap);
	VHAL_CHECK(factored.IsOk());
	VHAL_CHECK_NEAR(factored.Value().Determinant(), -1.0, 1e-12);

	ColumnVector<2, double> rhs;
	rhs.elements[0] = 2.0;
	rhs.elements[1] = 3.0;
	ColumnVector<2, double> solution = factored.Value().Solve(rhs);
	VHAL_CHECK_NEAR(solution.elements[0], 3.0, 1e-12);
	VHAL_CHECK_NEAR(solution.elements[1], 2.0, 1e-12);
}


// [[1, 2], [2, 4]] has rank one: after the exchange, the second pivot is exactly zero. The result is the error, not a value.
void CheckExactlySingular() {
	Matrix<2, 2, float> singular;
	singular(0, 0) = 1.0f;
	singular(0, 1) = 2.0f;
	singular(1, 0) = 2.0f;
	singular(1, 1) = 4.0f;

	Result<LuDecomposition<2, float>, ResultStatus> factored = LuDecomposition<2, float>::Factor(singular);
	VHAL_CHECK(factored.IsErr());
	VHAL_CHECK(factored.Error() == ResultStatus::singular);
}


// [[1, 1], [1, 1 + 1e-9]] is nearly singular: its determinant is 1e-9. The default tolerance is about 4e-16 for this matrix, so
// the factors are taken and the determinant is 1e-9. A tolerance scale of 1e7 raises the tolerance to about 4e-9, which is above the
// pivot, so the same matrix is reported singular.
void CheckNearlySingularBothWays() {
	Matrix<2, 2, double> nearly;
	nearly(0, 0) = 1.0;
	nearly(0, 1) = 1.0;
	nearly(1, 0) = 1.0;
	nearly(1, 1) = 1.0 + 1e-9;

	Result<LuDecomposition<2, double>, ResultStatus> factored = LuDecomposition<2, double>::Factor(nearly);
	VHAL_CHECK(factored.IsOk());

	// The second pivot is 1 + 1e-9 minus 1, so its rounding is relative to 1, not to 1e-9: the check is relative to the determinant.
	VHAL_CHECK_NEAR(factored.Value().Determinant() / 1e-9, 1.0, 1e-6);

	Result<LuDecomposition<2, double>, ResultStatus> refused = LuDecomposition<2, double>::Factor(nearly, 1e7);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK(refused.Error() == ResultStatus::singular);
}


// A times its inverse is the identity: 1e-12 in double, 1e-5 in float.
void CheckInverse() {
	Result<LuDecomposition<3, double>, ResultStatus> factored = LuDecomposition<3, double>::Factor(ClassicMatrix());
	VHAL_CHECK(factored.IsOk());

	Matrix<3, 3, double> inverse = factored.Value().Inverse();
	Matrix<3, 3, double> product = ClassicMatrix() * inverse;
	for (std::size_t row = 0; row < 3; row++) {
		for (std::size_t column = 0; column < 3; column++) {
			double expected = row == column ? 1.0 : 0.0;
			VHAL_CHECK_NEAR(product(row, column), expected, 1e-12);
		}
	}

	Matrix<3, 3, float> single;
	Matrix<3, 3, double> source = ClassicMatrix();
	for (std::size_t index = 0; index < 9; index++) {
		single.elements[index] = static_cast<float>(source.elements[index]);
	}

	Result<LuDecomposition<3, float>, ResultStatus> singleFactored = LuDecomposition<3, float>::Factor(single);
	VHAL_CHECK(singleFactored.IsOk());
	Matrix<3, 3, float> singleInverse = singleFactored.Value().Inverse();
	Matrix<3, 3, float> singleProduct = single * singleInverse;
	for (std::size_t row = 0; row < 3; row++) {
		for (std::size_t column = 0; column < 3; column++) {
			double expected = row == column ? 1.0 : 0.0;
			VHAL_CHECK_NEAR(singleProduct(row, column), expected, 1e-5);
		}
	}
}


// The verdict does not depend on the scale: the tolerance is relative to the largest element, so the nearly singular matrix is factored by
// default and refused with the scale 1e7 at 1e10 and at 1e-10 alike.
void CheckScaleInvariant() {
	double scales[] = { 1e10, 1e-10 };
	for (double scale : scales) {
		Matrix<2, 2, double> nearly;
		nearly(0, 0) = scale;
		nearly(0, 1) = scale;
		nearly(1, 0) = scale;
		nearly(1, 1) = scale * (1.0 + 1e-9);

		Result<LuDecomposition<2, double>, ResultStatus> factored = LuDecomposition<2, double>::Factor(nearly);
		VHAL_CHECK(factored.IsOk());

		Result<LuDecomposition<2, double>, ResultStatus> refused = LuDecomposition<2, double>::Factor(nearly, 1e7);
		VHAL_CHECK(refused.IsErr());
		VHAL_CHECK(refused.Error() == ResultStatus::singular);
	}
}


// [[1, 2, 3], [4, 5, 6], [7, 8, 9]] has rank two. Its elimination leaves a last pivot of rounding size, which the default tolerance
// takes as zero, in float and in double.
void CheckRankDeficient() {
	Matrix<3, 3, double> rankDouble;
	Matrix<3, 3, float> rankFloat;
	for (std::size_t index = 0; index < 9; index++) {
		rankDouble.elements[index] = static_cast<double>(index + 1);
		rankFloat.elements[index] = static_cast<float>(index + 1);
	}

	Result<LuDecomposition<3, double>, ResultStatus> refusedDouble = LuDecomposition<3, double>::Factor(rankDouble);
	VHAL_CHECK(refusedDouble.IsErr());
	VHAL_CHECK(refusedDouble.Error() == ResultStatus::singular);

	Result<LuDecomposition<3, float>, ResultStatus> refusedFloat = LuDecomposition<3, float>::Factor(rankFloat);
	VHAL_CHECK(refusedFloat.IsErr());
	VHAL_CHECK(refusedFloat.Error() == ResultStatus::singular);
}


// A NaN pivot is singular, in float and in double: a NaN on the diagonal of the first column, and a NaN that reaches the last pivot
// through the elimination.
void CheckNaNIsSingular() {
	Matrix<2, 2, double> onDiagonal;
	onDiagonal(0, 0) = std::numeric_limits<double>::quiet_NaN();
	onDiagonal(0, 1) = 1.0;
	onDiagonal(1, 0) = 1.0;
	onDiagonal(1, 1) = 1.0;

	Result<LuDecomposition<2, double>, ResultStatus> refusedDiagonal = LuDecomposition<2, double>::Factor(onDiagonal);
	VHAL_CHECK(refusedDiagonal.IsErr());
	VHAL_CHECK(refusedDiagonal.Error() == ResultStatus::singular);

	Matrix<2, 2, double> lastPivot;
	lastPivot(0, 0) = 1.0;
	lastPivot(0, 1) = 1.0;
	lastPivot(1, 0) = 1.0;
	lastPivot(1, 1) = std::numeric_limits<double>::quiet_NaN();

	Result<LuDecomposition<2, double>, ResultStatus> refusedLast = LuDecomposition<2, double>::Factor(lastPivot);
	VHAL_CHECK(refusedLast.IsErr());
	VHAL_CHECK(refusedLast.Error() == ResultStatus::singular);

	Matrix<2, 2, float> singleOnDiagonal;
	singleOnDiagonal(0, 0) = std::numeric_limits<float>::quiet_NaN();
	singleOnDiagonal(0, 1) = 1.0f;
	singleOnDiagonal(1, 0) = 1.0f;
	singleOnDiagonal(1, 1) = 1.0f;

	Result<LuDecomposition<2, float>, ResultStatus> singleRefused = LuDecomposition<2, float>::Factor(singleOnDiagonal);
	VHAL_CHECK(singleRefused.IsErr());
	VHAL_CHECK(singleRefused.Error() == ResultStatus::singular);

	Matrix<2, 2, float> singleLast;
	singleLast(0, 0) = 1.0f;
	singleLast(0, 1) = 1.0f;
	singleLast(1, 0) = 1.0f;
	singleLast(1, 1) = std::numeric_limits<float>::quiet_NaN();

	Result<LuDecomposition<2, float>, ResultStatus> singleLastRefused = LuDecomposition<2, float>::Factor(singleLast);
	VHAL_CHECK(singleLastRefused.IsErr());
	VHAL_CHECK(singleLastRefused.Error() == ResultStatus::singular);
}


}


int main() {
	CheckClassicSystem();
	CheckClassicSystemFloat();
	CheckRowExchange();
	CheckExactlySingular();
	CheckNearlySingularBothWays();
	CheckInverse();
	CheckScaleInvariant();
	CheckRankDeficient();
	CheckNaNIsSingular();
	return VhalCheck::Finish("Lu");
}
