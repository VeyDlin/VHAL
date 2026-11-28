#pragma once
#include <concepts>
#include <cstddef>


// The scalar types of the matrix blocks: single and double precision floating point. Any other type is a compile error.
template<typename T>
concept MatrixScalar = std::same_as<T, float> || std::same_as<T, double>;


// A matrix of Rows by Cols elements, stored row by row. The sizes are template arguments, so a product whose inner sizes differ
// does not compile. The product and the transpose follow Golub and Van Loan, Matrix Computations, 4th ed., section 1.1.
template<std::size_t Rows, std::size_t Cols, MatrixScalar T>
struct Matrix {
    T elements[Rows * Cols] = {};

    static constexpr Matrix Zero() {
        return Matrix{};
    }

    static constexpr Matrix Identity() requires (Rows == Cols) {
        Matrix result;
        for (std::size_t index = 0; index < Rows; index++) {
            result(index, index) = T{1};
        }

        return result;
    }

    constexpr T& operator()(std::size_t row, std::size_t column) {
        return elements[row * Cols + column];
    }

    constexpr const T& operator()(std::size_t row, std::size_t column) const {
        return elements[row * Cols + column];
    }

    constexpr Matrix<Cols, Rows, T> Transposed() const {
        Matrix<Cols, Rows, T> result;
        for (std::size_t row = 0; row < Rows; row++) {
            for (std::size_t column = 0; column < Cols; column++) {
                result(column, row) = (*this)(row, column);
            }
        }

        return result;
    }

    constexpr Matrix operator+(const Matrix& other) const {
        Matrix result;
        for (std::size_t index = 0; index < Rows * Cols; index++) {
            result.elements[index] = elements[index] + other.elements[index];
        }

        return result;
    }

    constexpr Matrix operator-(const Matrix& other) const {
        Matrix result;
        for (std::size_t index = 0; index < Rows * Cols; index++) {
            result.elements[index] = elements[index] - other.elements[index];
        }

        return result;
    }

    constexpr Matrix operator*(T factor) const {
        Matrix result;
        for (std::size_t index = 0; index < Rows * Cols; index++) {
            result.elements[index] = elements[index] * factor;
        }

        return result;
    }

    // The product of a Rows by Cols matrix and a Cols by Columns matrix. A product whose inner sizes differ has no overload.
    template<std::size_t Columns>
    constexpr Matrix<Rows, Columns, T> operator*(const Matrix<Cols, Columns, T>& other) const {
        Matrix<Rows, Columns, T> result;
        for (std::size_t row = 0; row < Rows; row++) {
            for (std::size_t column = 0; column < Columns; column++) {
                T sum = T{0};
                for (std::size_t inner = 0; inner < Cols; inner++) {
                    sum += (*this)(row, inner) * other(inner, column);
                }

                result(row, column) = sum;
            }
        }

        return result;
    }
};


// A column vector of N elements. The name Vector is taken by Memory::Vector.
template<std::size_t N, MatrixScalar T>
using ColumnVector = Matrix<N, 1, T>;
