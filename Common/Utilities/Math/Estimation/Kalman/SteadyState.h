#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <cstddef>


// The steady-state gain of a linear Kalman filter, as the limit of its recurrence. The covariance is propagated by the time update
// P- = F P F' + Q (Welch and Bishop, eq 1.10) and the measurement update with the gain K = P- H' S^-1, S = H P- H' + R (eq 1.11), and
// P = (I - K H) P- (eq 1.13). The gain of each pass is computed from the covariance of the previous one, and the recurrence is iterated
// from P = 0 until the gain changes by at most the tolerance, relative to the larger of one and the gain's largest element. The iteration
// runs at compile time inside the builder, so the gain is a constant of the filter type. The iteration cap is a compile error.
//
// The convergence rate is not bounded here: the cap decides, and a recurrence that needs more passes is refused with a message.
namespace Estimation {


namespace SteadyStateDetail {


// The number of passes the iteration may take before the builder refuses the configuration.
inline constexpr std::size_t passCap = 10000;


// The absolute value, for the constant evaluation of the iteration.
template<MatrixScalar T>
constexpr T Magnitude(T value) {
	return value < T{0} ? -value : value;
}


// The inverse of a small square matrix by Gauss-Jordan elimination with partial pivoting. The innovation covariance is positive
// definite when the measurement noise is, so a zero pivot is a configuration that the builder refuses.
template<MatrixScalar T, std::size_t M>
constexpr Matrix<M, M, T> InverseOf(Matrix<M, M, T> value) {
	Matrix<M, M, T> inverse = Matrix<M, M, T>::Identity();
	for (std::size_t column = 0; column < M; column++) {
		std::size_t pivot = column;
		for (std::size_t row = column + 1; row < M; row++) {
			if (Magnitude(value(row, column)) > Magnitude(value(pivot, column))) {
				pivot = row;
			}
		}

		for (std::size_t j = 0; j < M; j++) {
			const T swapValue = value(column, j);
			value(column, j) = value(pivot, j);
			value(pivot, j) = swapValue;

			const T swapInverse = inverse(column, j);
			inverse(column, j) = inverse(pivot, j);
			inverse(pivot, j) = swapInverse;
		}

		const T diagonal = value(column, column);
		Require<"Kalman: the innovation covariance of the steady gain is singular">(diagonal != T{0});
		for (std::size_t j = 0; j < M; j++) {
			value(column, j) = value(column, j) / diagonal;
			inverse(column, j) = inverse(column, j) / diagonal;
		}

		for (std::size_t row = 0; row < M; row++) {
			if (row == column) {
				continue;
			}

			const T factor = value(row, column);
			for (std::size_t j = 0; j < M; j++) {
				value(row, j) = value(row, j) - factor * value(column, j);
				inverse(row, j) = inverse(row, j) - factor * inverse(column, j);
			}
		}
	}

	return inverse;
}


// The steady gain of the recurrence of an N-state, M-measurement filter, from the transition F, the process noise Q, the measurement H and
// the measurement noise R. The tolerance is relative to max(1, the largest gain element).
template<MatrixScalar T, std::size_t N, std::size_t M>
constexpr Matrix<N, M, T> Gain(const Matrix<N, N, T>& transition, const Matrix<N, N, T>& process, const Matrix<M, N, T>& measurement,
	const Matrix<M, M, T>& noise, T tolerance) {
	Matrix<N, N, T> predicted = process;
	Matrix<N, M, T> previous = Matrix<N, M, T>::Zero();
	for (std::size_t pass = 0; pass < passCap; pass++) {
		const Matrix<N, M, T> crossCovariance = predicted * measurement.Transposed();
		const Matrix<M, M, T> innovation = measurement * crossCovariance + noise;
		const Matrix<N, M, T> gain = crossCovariance * InverseOf<T, M>(innovation);

		T change = T{0};
		T largest = T{1};
		for (std::size_t row = 0; row < N; row++) {
			for (std::size_t column = 0; column < M; column++) {
				const T difference = Magnitude(gain(row, column) - previous(row, column));
				if (difference > change) {
					change = difference;
				}

				if (Magnitude(gain(row, column)) > largest) {
					largest = Magnitude(gain(row, column));
				}
			}
		}

		if (pass > 0 && change <= tolerance * largest) {
			return gain;
		}

		previous = gain;
		const Matrix<N, N, T> posterior = (Matrix<N, N, T>::Identity() - gain * measurement) * predicted;
		predicted = transition * posterior * transition.Transposed() + process;
	}

	Require<"Kalman: the steady gain does not converge within the iteration cap; the filter is not steady">(false);
	return previous;
}


}


}
