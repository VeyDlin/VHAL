#pragma once
#include <cstddef>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>


// Cholesky decomposition, A = L L^T, of a symmetric positive definite matrix (Golub and Van Loan, Matrix Computations, 4th ed.,
// section 4.2). Only the lower triangle of the input is read. A diagonal value that is not positive, after the earlier columns are
// removed, means the matrix is not positive definite: Factor returns singular.
template<std::size_t N, MatrixScalar T>
class CholeskyDecomposition {
private:
	Matrix<N, N, T> lower;

public:
	// The factors, with the status returned directly: ok, or singular when a diagonal value is not positive. This form is a constant
	// expression, so a builder that inverts a matrix at compile time uses it; Factor returns the same result in a Result.
	//
	// The loop is written out here rather than shared with Factor: a shared core, whether a free function of the decomposition or a
	// member, changes the code that the Result path generates, by 12 bytes in the Arm inverse kinematics. The two forms are kept as they
	// are for the size of their users.
	static constexpr ResultStatus Factor(const Matrix<N, N, T>& input, CholeskyDecomposition& decomposition) {
		for (std::size_t column = 0; column < N; column++) {
			T diagonal = input(column, column);
			for (std::size_t inner = 0; inner < column; inner++) {
				diagonal -= decomposition.lower(column, inner) * decomposition.lower(column, inner);
			}

			// The negated comparison also rejects a NaN.
			if (!(diagonal > T{0})) {
				return ResultStatus::singular;
			}

			T root = SquareRoot(diagonal);
			decomposition.lower(column, column) = root;
			for (std::size_t row = column + 1; row < N; row++) {
				T value = input(row, column);
				for (std::size_t inner = 0; inner < column; inner++) {
					value -= decomposition.lower(row, inner) * decomposition.lower(column, inner);
				}

				decomposition.lower(row, column) = value / root;
			}
		}

		return ResultStatus::ok;
	}


	static Result<CholeskyDecomposition, ResultStatus> Factor(const Matrix<N, N, T>& input) {
		CholeskyDecomposition decomposition;
		for (std::size_t column = 0; column < N; column++) {
			T diagonal = input(column, column);
			for (std::size_t inner = 0; inner < column; inner++) {
				diagonal -= decomposition.lower(column, inner) * decomposition.lower(column, inner);
			}

			// The negated comparison also rejects a NaN.
			if (!(diagonal > T{0})) {
				return ResultStatus::singular;
			}

			T root = SquareRoot(diagonal);
			decomposition.lower(column, column) = root;
			for (std::size_t row = column + 1; row < N; row++) {
				T value = input(row, column);
				for (std::size_t inner = 0; inner < column; inner++) {
					value -= decomposition.lower(row, inner) * decomposition.lower(column, inner);
				}

				decomposition.lower(row, column) = value / root;
			}
		}

		return decomposition;
	}

	// Solves A x = rhs: forward with L, then backward with L^T.
	constexpr ColumnVector<N, T> Solve(const ColumnVector<N, T>& rhs) const {
		ColumnVector<N, T> solution = rhs;
		for (std::size_t row = 0; row < N; row++) {
			for (std::size_t column = 0; column < row; column++) {
				solution.elements[row] -= lower(row, column) * solution.elements[column];
			}

			solution.elements[row] = solution.elements[row] / lower(row, row);
		}

		for (std::size_t row = N; row-- > 0;) {
			for (std::size_t column = row + 1; column < N; column++) {
				solution.elements[row] -= lower(column, row) * solution.elements[column];
			}

			solution.elements[row] = solution.elements[row] / lower(row, row);
		}

		return solution;
	}

	// The inverse, column by column: column j is the solution for the j-th unit vector.
	constexpr Matrix<N, N, T> Inverse() const {
		Matrix<N, N, T> result;
		for (std::size_t column = 0; column < N; column++) {
			ColumnVector<N, T> unit = ColumnVector<N, T>::Zero();
			unit.elements[column] = T{1};
			ColumnVector<N, T> solution = Solve(unit);
			for (std::size_t row = 0; row < N; row++) {
				result(row, column) = solution.elements[row];
			}
		}

		return result;
	}

	// The square of the product of the diagonal of L.
	constexpr T Determinant() const {
		T product = T{1};
		for (std::size_t index = 0; index < N; index++) {
			product *= lower(index, index) * lower(index, index);
		}

		return product;
	}
};
