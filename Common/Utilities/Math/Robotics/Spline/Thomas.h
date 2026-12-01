#pragma once
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <span>


// The Thomas algorithm: the solution of a tridiagonal system, in the forward sweep and the back substitution of Gaussian elimination
// without pivoting. Row k of the system is lower[k] x[k-1] + diagonal[k] x[k] + upper[k] x[k+1] = rhs[k]; lower of row 0 and upper of
// the last row are not used. The system is stable when it is diagonally dominant, as the splines of Cubic.h are. A zero pivot is
// refused with singular.
//
// The rows come from a callable, so the caller stores no matrix: row(k) returns the four entries of row k. The solution and the sweep
// are caller storage of the count entries each. The sweep holds the upper entries of the factored system; the solution holds the
// forward-swept right-hand side during the forward sweep and the solution after the back substitution.


namespace Robotics::Spline {


template<std::floating_point T>
struct TridiagonalRow {
	T lower{};
	T diagonal{};
	T upper{};
	T rhs{};
};


// Solves the system with count unknowns into solution. The count is at least one, and both spans hold count entries.
template<std::floating_point T, typename RowFunction>
ResultStatus SolveTridiagonal(std::size_t count, RowFunction row, std::span<T> solution, std::span<T> sweep) {
	if (count == 0 || solution.size() < count || sweep.size() < count) {
		return ResultStatus::invalidParameter;
	}

	for (std::size_t index = 0; index < count; ++index) {
		const TridiagonalRow<T> current = row(index);

		T denominator = current.diagonal;
		T forwardRhs = current.rhs;
		if (index > 0) {
			denominator -= current.lower * sweep[index - 1];
			forwardRhs -= current.lower * solution[index - 1];
		}

		if (denominator == T(0)) {
			return ResultStatus::singular;
		}

		sweep[index] = current.upper / denominator;
		solution[index] = forwardRhs / denominator;
	}

	for (std::size_t index = count - 1; index > 0; --index) {
		solution[index - 1] -= sweep[index - 1] * solution[index];
	}

	return ResultStatus::ok;
}


}
