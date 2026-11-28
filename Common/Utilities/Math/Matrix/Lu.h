#pragma once
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>


// LU decomposition with partial pivoting, PA = LU (Golub and Van Loan, Matrix Computations, 4th ed., section 3.4). Factor once
// for a system, then solve for each right-hand side. A pivot whose magnitude is at most the tolerance makes the matrix singular.
// The tolerance is toleranceScale * epsilon * N * the largest magnitude of the input, so it scales with the matrix.
template<std::size_t N, MatrixScalar T>
class LuDecomposition {
private:
    Matrix<N, N, T> factors;
    std::size_t pivots[N] = {};
    int permutationSign = 1;

public:
    // Returns the factors, or singular when a pivot is within the tolerance.
    static Result<LuDecomposition, ResultStatus> Factor(const Matrix<N, N, T>& input, T toleranceScale = T{1}) {
        LuDecomposition decomposition;
        decomposition.factors = input;

        T largest = T{0};
        for (std::size_t index = 0; index < N * N; index++) {
            T magnitude = std::abs(input.elements[index]);
            if (magnitude > largest) {
                largest = magnitude;
            }
        }

        T tolerance = toleranceScale * std::numeric_limits<T>::epsilon() * static_cast<T>(N) * largest;
        for (std::size_t column = 0; column < N; column++) {
            std::size_t pivotRow = column;
            for (std::size_t row = column + 1; row < N; row++) {
                if (std::abs(decomposition.factors(row, column)) > std::abs(decomposition.factors(pivotRow, column))) {
                    pivotRow = row;
                }
            }

            decomposition.pivots[column] = pivotRow;
            if (pivotRow != column) {
                for (std::size_t inner = 0; inner < N; inner++) {
                    std::swap(decomposition.factors(column, inner), decomposition.factors(pivotRow, inner));
                }

                decomposition.permutationSign = -decomposition.permutationSign;
            }

            T pivot = decomposition.factors(column, column);
            if (std::abs(pivot) <= tolerance) {
                return ResultStatus::singular;
            }

            for (std::size_t row = column + 1; row < N; row++) {
                decomposition.factors(row, column) = decomposition.factors(row, column) / pivot;
                for (std::size_t inner = column + 1; inner < N; inner++) {
                    decomposition.factors(row, inner) -= decomposition.factors(row, column) * decomposition.factors(column, inner);
                }
            }
        }

        return decomposition;
    }

    // Solves A x = rhs with the factors of A.
    ColumnVector<N, T> Solve(const ColumnVector<N, T>& rhs) const {
        ColumnVector<N, T> permuted = rhs;
        for (std::size_t column = 0; column < N; column++) {
            std::swap(permuted.elements[column], permuted.elements[pivots[column]]);
        }

        // Forward substitution with the unit lower factor.
        for (std::size_t row = 0; row < N; row++) {
            for (std::size_t column = 0; column < row; column++) {
                permuted.elements[row] -= factors(row, column) * permuted.elements[column];
            }
        }

        // Back substitution with the upper factor.
        for (std::size_t row = N; row-- > 0;) {
            for (std::size_t column = row + 1; column < N; column++) {
                permuted.elements[row] -= factors(row, column) * permuted.elements[column];
            }

            permuted.elements[row] = permuted.elements[row] / factors(row, row);
        }

        return permuted;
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

    // The product of the diagonal of the upper factor, with the sign of the row exchanges.
    T Determinant() const {
        T product = static_cast<T>(permutationSign);
        for (std::size_t index = 0; index < N; index++) {
            product *= factors(index, index);
        }

        return product;
    }
};
