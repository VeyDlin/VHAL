#pragma once
#include <cmath>
#include <cstddef>
#include <Utilities/Math/Matrix/Matrix.h>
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

            T root = std::sqrt(diagonal);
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
    ColumnVector<N, T> Solve(const ColumnVector<N, T>& rhs) const {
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
    Matrix<N, N, T> Inverse() const {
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
    T Determinant() const {
        T product = T{1};
        for (std::size_t index = 0; index < N; index++) {
            product *= lower(index, index) * lower(index, index);
        }

        return product;
    }
};
