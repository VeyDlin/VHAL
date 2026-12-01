#pragma once
#include <VHAL.h>
#include <Utilities/Math/Finite.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>


namespace Tuning {


// The vertex of the parabola through three points, and the status of the fit. The status is invalidParameter when an abscissa or a value
// is not finite, when the abscissae are not in order x0 < x1 < x2, or when the three values have no curvature (the denominator is zero).
// On a refusal the vertex is the middle abscissa x1, so the caller keeps its best sampled point.
template<std::floating_point RealType>
struct ParabolicVertexResult {
	RealType vertex;
	ResultStatus status;
};


// The vertex of the parabola through (x0, f0), (x1, f1) and (x2, f2), by the formula of Brent (1973), chapter 5, section 4, eqs. (4.3)
// to (4.5): with N = (x1 - x0)^2 (f1 - f2) - (x1 - x2)^2 (f1 - f0) and D = (x1 - x0)(f1 - f2) - (x1 - x2)(f1 - f0), the vertex is
// x1 - N / (2 D). The fit does not require a minimum or a maximum at x1, and it does not check that the vertex lies in [x0, x2]; the
// caller does that check.
template<std::floating_point RealType>
class ParabolicVertex {
public:
	static ParabolicVertexResult<RealType> Fit(RealType x0, RealType f0, RealType x1, RealType f1, RealType x2, RealType f2) {
		const bool finite = IsFinite(x0) && IsFinite(x1) && IsFinite(x2) && IsFinite(f0) && IsFinite(f1) &&
			IsFinite(f2);
		const bool ordered = x0 < x1 && x1 < x2;
		if (!finite || !ordered) {
			return ParabolicVertexResult<RealType>{x1, ResultStatus::invalidParameter};
		}

		const RealType left = x1 - x0;
		const RealType right = x1 - x2;
		const RealType numerator = left * left * (f1 - f2) - right * right * (f1 - f0);
		const RealType denominator = left * (f1 - f2) - right * (f1 - f0);
		if (denominator == RealType(0)) {
			return ParabolicVertexResult<RealType>{x1, ResultStatus::invalidParameter};
		}

		const RealType vertex = x1 - RealType(0.5) * numerator / denominator;
		if (!IsFinite(vertex)) {
			return ParabolicVertexResult<RealType>{x1, ResultStatus::invalidParameter};
		}

		return ParabolicVertexResult<RealType>{vertex, ResultStatus::ok};
	}
};


}
