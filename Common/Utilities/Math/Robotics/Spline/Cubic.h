#pragma once
#include <Utilities/Math/Finite.h>
#include <Utilities/Math/Robotics/Point.h>
#include <Utilities/Math/Robotics/Spline/Thomas.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <span>


// An interpolating cubic spline through knots (x_i, y_i) with strictly increasing x. The spline is C2 on the knots, and one end
// condition is required: Natural (second derivative 0 at both ends), Clamped (first derivative d0 and d1 at the ends), or NotAKnot
// (third derivative continuous at the second and the penultimate knot). Natural and Clamped need at least two knots, NotAKnot at least
// four: each condition takes its own minimum.
//
// The unknowns are the second derivatives sigma_i at the knots (the system is derived in the wiki CubicSpline.md). Each interval has S_i(x) = y_i + b_i t + (sigma_i / 2) t^2 + (sigma_{i+1} - sigma_i) / (6 h_i) t^3, with t = x - x_i,
// h_i = x_{i+1} - x_i, and b_i = (y_{i+1} - y_i) / h_i - h_i (2 sigma_i + sigma_{i+1}) / 6.
//
// The end values sigma_0 and sigma_{n-1} are written as a linear function of their neighbours, sigma_0 = alpha + beta sigma_1 +
// gamma sigma_2 (and the mirror at the other end). This removes the two end unknowns, and the interior equations are tridiagonal in
// sigma_1 .. sigma_{n-2}, solved by the Thomas algorithm of Thomas.h. The coefficients are
//   Natural:   alpha = beta = gamma = 0 (the two ends are 0).
//   Clamped:   alpha = 3 (Delta_0 - d0) / h_0, beta = -1/2, gamma = 0 (and alpha' = 3 (d1 - Delta_{n-2}) / h_{n-2}, beta' = -1/2).
//   NotAKnot:  beta = (h_0 + h_1) / h_1, gamma = -h_0 / h_1 (and beta' = (h_{n-3} + h_{n-2}) / h_{n-3}, gamma' = -h_{n-2} / h_{n-3}).
//
// Storage: the knots, the second derivatives and the sweep of the solver, four arrays of Capacity values. The clamp values and the
// derivative methods are compile-time: they are not stored.
//
// Outside the knots, Value extends the end cubic. Derivative and Curvature exist only with the Derivatives module.


namespace Robotics::Spline {


enum class EndCondition : int {
	none,
	natural,
	clamped,
	notAKnot
};


// The configuration of a cubic spline. The number type is float or double. Exactly one end condition is required.
template<std::floating_point T>
class CubicBuilder {
public:
	using Real = T;


private:
	EndCondition condition = EndCondition::none;
	T clampStartValue{};
	T clampEndValue{};
	int endSelections = 0;
	bool derivativesSelected = false;


public:
	constexpr CubicBuilder& Natural() {
		condition = EndCondition::natural;
		++endSelections;
		return *this;
	}


	// The first derivative at the first knot (start) and at the last knot (end).
	constexpr CubicBuilder& Clamped(T start, T end) {
		condition = EndCondition::clamped;
		clampStartValue = start;
		clampEndValue = end;
		++endSelections;
		return *this;
	}


	constexpr CubicBuilder& NotAKnot() {
		condition = EndCondition::notAKnot;
		++endSelections;
		return *this;
	}


	// Declares Derivative() and Curvature() on the spline.
	constexpr CubicBuilder& Derivatives() {
		derivativesSelected = true;
		return *this;
	}


	constexpr int EndSelections() const {
		return endSelections;
	}


	constexpr EndCondition Condition() const {
		return condition;
	}


	constexpr T ClampStart() const {
		return clampStartValue;
	}


	constexpr T ClampEnd() const {
		return clampEndValue;
	}


	constexpr bool UsesDerivatives() const {
		return derivativesSelected;
	}
};


template<auto Make, std::size_t Capacity>
class Cubic {
public:
	using Config = decltype(Make());
	using Real = typename Config::Real;


private:
	static constexpr Config config = Make();
	static constexpr EndCondition condition = config.Condition();
	static constexpr bool derivatives = config.UsesDerivatives();
	static constexpr std::size_t minimumKnots = condition == EndCondition::notAKnot ? 4 : 2;

	static_assert(config.EndSelections() == 1, "Cubic: one end condition");
	static_assert(Capacity >= 2, "Cubic: the capacity is at least two knots");
	static_assert(condition != EndCondition::notAKnot || Capacity >= 4, "Cubic: NotAKnot needs a capacity of four knots");

	std::size_t count = 0;
	Real knotX[Capacity]{};
	Real knotY[Capacity]{};
	Real sigma[Capacity]{};
	Real sweep[Capacity]{};


	constexpr Real Interval(std::size_t index) const {
		return knotX[index + 1] - knotX[index];
	}


	constexpr Real Slope(std::size_t index) const {
		return (knotY[index + 1] - knotY[index]) / Interval(index);
	}


	// The index i with x_i <= x < x_{i+1}, clamped to the first and the last interval.
	std::size_t FindInterval(Real x) const {
		std::size_t low = 0;
		std::size_t high = count - 1;
		while (high - low > 1) {
			const std::size_t middle = (low + high) / 2;
			if (knotX[middle] <= x) {
				low = middle;
			} else {
				high = middle;
			}
		}
		return low;
	}


public:
	// Fits the spline through the points. The points need strictly increasing x, and finite x and y whose spacing is finite too. A
	// count below the minimum of the end condition (two for Natural and Clamped, four for NotAKnot), an unsorted x, or a value or
	// spacing that is not finite is refused with invalidParameter, and a count above the capacity with outOfRange. A refused fit
	// keeps the previous spline.
	ResultStatus Fit(std::span<const PlanePoint<Real>> points) {
		const std::size_t n = points.size();
		if (n > Capacity) {
			return ResultStatus::outOfRange;
		}
		if (n < minimumKnots) {
			return ResultStatus::invalidParameter;
		}
		for (std::size_t index = 0; index < n; ++index) {
			if (!IsFinite(points[index].x) || !IsFinite(points[index].y)) {
				return ResultStatus::invalidParameter;
			}
			if (index + 1 < n) {
				const Real spacing = points[index + 1].x - points[index].x;
				if (!(spacing > Real(0)) || !IsFinite(spacing)) {
					return ResultStatus::invalidParameter;
				}
			}
		}

		for (std::size_t index = 0; index < n; ++index) {
			knotX[index] = points[index].x;
			knotY[index] = points[index].y;
		}
		count = n;

		// Two knots have no interior unknown: the spline is one cubic. Natural has both second derivatives 0. Clamped solves the two end
		// equations 2 sigma_0 + sigma_1 = 6 (Delta - d0) / h and sigma_0 + 2 sigma_1 = 6 (d1 - Delta) / h, with Delta = (y_1 - y_0) / h.
		if (n == 2) {
			sigma[0] = Real(0);
			sigma[1] = Real(0);
			if constexpr (condition == EndCondition::clamped) {
				const Real leftEquation = Real(6) * (Slope(0) - config.ClampStart()) / Interval(0);
				const Real rightEquation = Real(6) * (config.ClampEnd() - Slope(0)) / Interval(0);
				sigma[0] = (Real(2) * leftEquation - rightEquation) / Real(3);
				sigma[1] = (Real(2) * rightEquation - leftEquation) / Real(3);
			}
			return ResultStatus::ok;
		}

		Real leftAlpha{};
		Real leftBeta{};
		Real leftGamma{};
		Real rightAlpha{};
		Real rightBeta{};
		Real rightGamma{};

		if constexpr (condition == EndCondition::clamped) {
			leftAlpha = Real(3) * (Slope(0) - config.ClampStart()) / Interval(0);
			leftBeta = Real(-0.5);
			rightAlpha = Real(3) * (config.ClampEnd() - Slope(n - 2)) / Interval(n - 2);
			rightBeta = Real(-0.5);
		} else if constexpr (condition == EndCondition::notAKnot) {
			leftBeta = (Interval(0) + Interval(1)) / Interval(1);
			leftGamma = -Interval(0) / Interval(1);
			rightBeta = (Interval(n - 3) + Interval(n - 2)) / Interval(n - 3);
			rightGamma = -Interval(n - 2) / Interval(n - 3);
		}

		// The interior unknowns are sigma_1 .. sigma_{n-2}: unknown u is sigma_{u+1}, and the last unknown is m - 1.
		const std::size_t m = n - 2;
		auto row = [&](std::size_t u) -> TridiagonalRow<Real> {
			const std::size_t k = u + 1;
			TridiagonalRow<Real> current{};
			current.lower = Interval(k - 1);
			current.diagonal = Real(2) * (Interval(k - 1) + Interval(k));
			current.upper = Interval(k);
			current.rhs = Real(6) * (Slope(k) - Slope(k - 1));

			if (u == 0) {
				current.rhs -= Interval(0) * leftAlpha;
				current.diagonal += Interval(0) * leftBeta;
				current.upper += Interval(0) * leftGamma;
				current.lower = Real(0);
			}
			if (u + 1 == m) {
				current.rhs -= Interval(n - 2) * rightAlpha;
				current.diagonal += Interval(n - 2) * rightBeta;
				current.lower += Interval(n - 2) * rightGamma;
				current.upper = Real(0);
			}
			return current;
		};

		// The solve cannot be singular here, so the knots and count written above are never left with a refused solve. The interior row
		// has diagonal 2 (h + h') and off-diagonal entries h and h', with every spacing h positive and finite (checked above): the
		// diagonal exceeds the two off-diagonals together by h + h'. The end rows keep that dominance: for Clamped the first row's diagonal
		// less its upper entry is 1.5 h0 + h1, and for NotAKnot it is 3 h0 + 3 h1, or 3 h0 + h1 + 2 h0^2 / h1, whichever form the sign of
		// h1 - h0^2 / h1 gives. A strictly dominant matrix has no zero pivot under Gaussian elimination without pivoting, so the
		// solve returns ok, and the status test below is kept for the contract.
		const ResultStatus status = SolveTridiagonal<Real>(
			m,
			row,
			std::span<Real>(sigma + 1, m),
			std::span<Real>(sweep, m));
		if (status != ResultStatus::ok) {
			return status;
		}

		sigma[0] = leftAlpha + leftBeta * sigma[1] + leftGamma * sigma[2];
		sigma[n - 1] = rightAlpha + rightBeta * sigma[n - 2] + rightGamma * sigma[n - 3];
		return ResultStatus::ok;
	}


	// Before a successful Fit, the value is zero.
	Real Value(Real x) const {
		if (count == 0) {
			return Real(0);
		}
		const std::size_t i = FindInterval(x);
		const Real t = x - knotX[i];
		const Real h = Interval(i);
		const Real b = Slope(i) - h * (Real(2) * sigma[i] + sigma[i + 1]) / Real(6);
		const Real c = sigma[i] / Real(2);
		const Real d = (sigma[i + 1] - sigma[i]) / (Real(6) * h);
		return knotY[i] + t * (b + t * (c + t * d));
	}


	Real Derivative(Real x) const requires (derivatives) {
		if (count == 0) {
			return Real(0);
		}
		const std::size_t i = FindInterval(x);
		const Real t = x - knotX[i];
		const Real h = Interval(i);
		const Real b = Slope(i) - h * (Real(2) * sigma[i] + sigma[i + 1]) / Real(6);
		const Real c = sigma[i] / Real(2);
		const Real d = (sigma[i + 1] - sigma[i]) / (Real(6) * h);
		return b + t * (Real(2) * c + Real(3) * d * t);
	}


	Real Curvature(Real x) const requires (derivatives) {
		if (count == 0) {
			return Real(0);
		}
		const std::size_t i = FindInterval(x);
		const Real t = x - knotX[i];
		const Real h = Interval(i);
		const Real c = sigma[i] / Real(2);
		const Real d = (sigma[i + 1] - sigma[i]) / (Real(6) * h);
		return Real(2) * c + Real(6) * d * t;
	}
};


}
