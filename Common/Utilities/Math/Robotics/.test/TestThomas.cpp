#include <Utilities/Math/Robotics/Spline/Thomas.h>
#include <VhalCheck.h>
#include <array>


// Host tests of the tridiagonal solver: a diagonally dominant system with a known solution, and a zero pivot that is refused.
//
// Derived bound (set before the run). The test matrix has diagonal 4, sub- and super-diagonal -1, with n = 5. Each row has a margin
// of 2 over the sum of the other entries, so ||A^-1||_inf <= 1 / (4 - 2) = 1/2. The rounding of the forward and back substitution is
// a few eps times the row sums of |A| |x| (at most 6 * 5 = 30 for x with entries up to 5), so the residual is at most about 30 * 4 eps
// = 2.7e-14, and the error is at most ||A^-1|| times that: 1.4e-14. The check is 1e-12, a margin of about 70 times the derived bound.


namespace {


// The row of the test matrix, with the solution x = (1, 2, 3, 4, 5) written into the right-hand side.
Robotics::Spline::TridiagonalRow<double> TestRow(std::size_t index) {
	const std::array<double, 5> known = {1.0, 2.0, 3.0, 4.0, 5.0};
	Robotics::Spline::TridiagonalRow<double> row{};
	row.diagonal = 4.0;
	row.lower = index == 0 ? 0.0 : -1.0;
	row.upper = index + 1 == known.size() ? 0.0 : -1.0;
	row.rhs = 4.0 * known[index];
	if (index > 0) {
		row.rhs += -known[index - 1];
	}
	if (index + 1 < known.size()) {
		row.rhs += -known[index + 1];
	}
	return row;
}


void CheckKnownSolution() {
	std::array<double, 5> solution{};
	std::array<double, 5> sweep{};
	const ResultStatus status = Robotics::Spline::SolveTridiagonal<double>(
		5,
		[](std::size_t index) {
			return TestRow(index);
		},
		std::span<double>(solution),
		std::span<double>(sweep));

	VHAL_CHECK(status == ResultStatus::ok);
	VHAL_CHECK_NEAR(solution[0], 1.0, 1e-12);
	VHAL_CHECK_NEAR(solution[1], 2.0, 1e-12);
	VHAL_CHECK_NEAR(solution[2], 3.0, 1e-12);
	VHAL_CHECK_NEAR(solution[3], 4.0, 1e-12);
	VHAL_CHECK_NEAR(solution[4], 5.0, 1e-12);
}


void CheckZeroPivotRefused() {
	std::array<double, 2> solution{};
	std::array<double, 2> sweep{};
	const ResultStatus status = Robotics::Spline::SolveTridiagonal<double>(
		2,
		[](std::size_t index) {
			Robotics::Spline::TridiagonalRow<double> row{};
			row.diagonal = index == 0 ? 0.0 : 1.0;
			row.rhs = 1.0;
			return row;
		},
		std::span<double>(solution),
		std::span<double>(sweep));

	VHAL_CHECK(status == ResultStatus::singular);
}


}


int main() {
	CheckKnownSolution();
	CheckZeroPivotRefused();

	return VhalCheck::Finish("TestThomas");
}
