#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Finite.h>
#include <Utilities/Math/Tuning/Extremum/Parabola.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>


namespace Tuning {


// The configuration of a golden-section search. The builder accepts its calls in any order, and GoldenSearch checks the finished
// configuration. A call given twice is refused. MaxTies and NoiseMargin have defaults: 8 ties and a margin of zero.
template<std::floating_point T>
class GoldenSearchBuilder {
public:
	using Real = T;


private:
	T lowValue{};
	T highValue{};
	T toleranceValue{};
	T marginValue = T(0);
	uint32 maxTiesValue = 8;
	bool hasBracket = false;
	bool hasTolerance = false;
	bool hasMargin = false;
	bool hasMaxTies = false;
	bool hasParabolic = false;
	bool bracketRepeated = false;
	bool toleranceRepeated = false;
	bool marginRepeated = false;
	bool maxTiesRepeated = false;
	bool parabolicRepeated = false;


public:
	// The bracket: the search keeps the maximum of the objective between low and high.
	constexpr GoldenSearchBuilder& Bracket(T low, T high) {
		bracketRepeated = bracketRepeated || hasBracket;
		lowValue = low;
		highValue = high;
		hasBracket = true;
		return *this;
	}


	// The width of the bracket at which the search stops.
	constexpr GoldenSearchBuilder& Tolerance(T width) {
		toleranceRepeated = toleranceRepeated || hasTolerance;
		toleranceValue = width;
		hasTolerance = true;
		return *this;
	}


	// Two values within the margin are a tie. The bracket then keeps the side of the last improvement.
	constexpr GoldenSearchBuilder& NoiseMargin(T margin) {
		marginRepeated = marginRepeated || hasMargin;
		marginValue = margin;
		hasMargin = true;
		return *this;
	}


	// The number of ties in a row that end the search, so a flat objective ends it with the best point.
	constexpr GoldenSearchBuilder& MaxTies(uint32 ties) {
		maxTiesRepeated = maxTiesRepeated || hasMaxTies;
		maxTiesValue = ties;
		hasMaxTies = true;
		return *this;
	}


	// The vertex of the parabola through the best sample and its two neighbours, when the vertex lies between them.
	constexpr GoldenSearchBuilder& Parabolic() {
		parabolicRepeated = parabolicRepeated || hasParabolic;
		hasParabolic = true;
		return *this;
	}


	constexpr bool HasBracket() const {
		return hasBracket;
	}


	constexpr bool HasTolerance() const {
		return hasTolerance;
	}


	constexpr bool BracketRepeated() const {
		return bracketRepeated;
	}


	constexpr bool ToleranceRepeated() const {
		return toleranceRepeated;
	}


	constexpr bool MarginRepeated() const {
		return marginRepeated;
	}


	constexpr bool MaxTiesRepeated() const {
		return maxTiesRepeated;
	}


	constexpr bool ParabolicRepeated() const {
		return parabolicRepeated;
	}


	constexpr bool ParabolicValue() const {
		return hasParabolic;
	}


	constexpr T LowValue() const {
		return lowValue;
	}


	constexpr T HighValue() const {
		return highValue;
	}


	constexpr T ToleranceValue() const {
		return toleranceValue;
	}


	constexpr T MarginValue() const {
		return marginValue;
	}


	constexpr uint32 MaxTiesValue() const {
		return maxTiesValue;
	}
};


template<typename Builder>
concept GoldenSearchBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, GoldenSearchBuilder<typename Builder::Real>>;


// The golden-section search for a maximum, as a non-blocking stepper. Request returns the point to apply, Report takes the objective
// measured there, and Done turns true when the bracket is narrower than the tolerance, when the interior probes meet, or when the
// ties end the search. Each decision multiplies the width by 1/phi (Brent (1973), chapter 5, section 4, eq. (4.1)). A report that
// is not finite, or one without a request, is refused with invalidParameter, and the search does not move.
template<auto Make>
requires GoldenSearchBuilderType<decltype(Make())>
class GoldenSearch {
public:
	using Real = typename decltype(Make())::Real;


private:
	enum class Stage {
		first,
		second,
		search,
		done
	};

	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasBracket = config.HasBracket();
	static constexpr bool hasTolerance = config.HasTolerance();
	static constexpr bool hasParabolic = config.ParabolicValue();
	static constexpr Real lowLimit = config.LowValue();
	static constexpr Real highLimit = config.HighValue();
	static constexpr Real toleranceLimit = config.ToleranceValue();
	static constexpr Real marginLimit = config.MarginValue();
	static constexpr uint32 maxTies = config.MaxTiesValue();
	static constexpr Real inversePhi = Real(0.6180339887498949);
	static constexpr Real complement = Real(0.3819660112501051);

	static_assert(hasBracket, "GoldenSearch: give a Bracket");
	static_assert(hasTolerance, "GoldenSearch: give a Tolerance");
	static_assert(!config.BracketRepeated(), "GoldenSearch: give Bracket once");
	static_assert(!config.ToleranceRepeated(), "GoldenSearch: give Tolerance once");
	static_assert(!config.MarginRepeated(), "GoldenSearch: give NoiseMargin once");
	static_assert(!config.MaxTiesRepeated(), "GoldenSearch: give MaxTies once");
	static_assert(!config.ParabolicRepeated(), "GoldenSearch: give Parabolic once");
	static_assert(!hasBracket || (IsFinite(lowLimit) && IsFinite(highLimit)), "GoldenSearch: the bracket must be finite");
	static_assert(!hasBracket || lowLimit < highLimit, "GoldenSearch: the bracket low must be below the high");
	static_assert(!hasTolerance || toleranceLimit > Real(0), "GoldenSearch: the tolerance must be positive");
	static_assert(!hasTolerance || !hasBracket || toleranceLimit < highLimit - lowLimit,
		"GoldenSearch: the tolerance must be below the bracket width");
	static_assert(IsFinite(marginLimit) && marginLimit >= Real(0), "GoldenSearch: the noise margin must not be negative");
	static_assert(maxTies >= 1, "GoldenSearch: MaxTies needs at least one tie");

	Stage stage = Stage::first;
	Real lowPoint = lowLimit;
	Real highPoint = highLimit;
	Real firstPoint = lowLimit + complement * (highLimit - lowLimit);
	Real secondPoint = lowLimit + inversePhi * (highLimit - lowLimit);
	Real firstValue = Real(0);
	Real secondValue = Real(0);
	Real lowValue = Real(0);
	Real highValue = Real(0);
	bool firstKnown = false;
	bool secondKnown = false;
	bool hasLowValue = false;
	bool hasHighValue = false;
	bool pendingIsFirst = true;
	bool awaiting = false;
	bool lastUp = false;
	uint32 ties = 0;


public:
	// The point to apply. It stays the same until it is reported. After the stop it is the best point.
	Real Request() {
		if (stage == Stage::done) {
			return Best();
		}

		awaiting = true;
		return pendingIsFirst ? firstPoint : secondPoint;
	}


	// The objective measured at the requested point.
	ResultStatus Report(Real value) {
		if (stage == Stage::done || !awaiting || !IsFinite(value)) {
			return ResultStatus::invalidParameter;
		}

		awaiting = false;
		if (pendingIsFirst) {
			firstValue = value;
			firstKnown = true;
		} else {
			secondValue = value;
			secondKnown = true;
		}

		if (stage == Stage::first) {
			stage = Stage::second;
			pendingIsFirst = false;
			return ResultStatus::ok;
		}

		stage = Stage::search;
		Decide();
		return ResultStatus::ok;
	}


	bool Done() const {
		return stage == Stage::done;
	}


	Real Width() const {
		return highPoint - lowPoint;
	}


	// The best point, once Done() is true: the sample with the largest value, or with Parabolic, the vertex of that sample and its two
	// neighbours when the vertex lies between them.
	Real Best() const {
		SystemAssert(stage == Stage::done);

		const Real points[4] = {lowPoint, firstPoint, secondPoint, highPoint};
		const Real values[4] = {lowValue, firstValue, secondValue, highValue};
		const bool known[4] = {hasLowValue, firstKnown, secondKnown, hasHighValue};

		int best = -1;
		for (int index = 0; index < 4; index = index + 1) {
			if (known[index] && (best < 0 || values[index] > values[best])) {
				best = index;
			}
		}

		if constexpr (hasParabolic) {
			int left = best - 1;
			while (left >= 0 && !known[left]) {
				left = left - 1;
			}

			int right = best + 1;
			while (right < 4 && !known[right]) {
				right = right + 1;
			}

			if (left >= 0 && right < 4) {
				const ParabolicVertexResult<Real> vertex = ParabolicVertex<Real>::Fit(
					points[left],
					values[left],
					points[best],
					values[best],
					points[right],
					values[right]
				);
				if (vertex.status == ResultStatus::ok && vertex.vertex >= points[left] && vertex.vertex <= points[right]) {
					return vertex.vertex;
				}
			}
		}

		return points[best];
	}


private:
	void Finish() {
		stage = Stage::done;
		awaiting = false;
	}


	// Decides the bracket from the two measured interior values. A maximum below the second probe keeps the left part. A tie keeps the
	// side of the last improvement. After the update the new probe is not measured, so a stop here leaves it out of Best.
	void Decide() {
		const bool tie = std::fabs(firstValue - secondValue) <= marginLimit;
		bool keepLeft = firstValue > secondValue;
		if (tie) {
			ties = ties + 1;
			if (ties >= maxTies) {
				Finish();
				return;
			}
			keepLeft = !lastUp;
		} else {
			ties = 0;
		}

		if (keepLeft) {
			highPoint = secondPoint;
			highValue = secondValue;
			hasHighValue = true;
			secondPoint = firstPoint;
			secondValue = firstValue;
			secondKnown = true;
			firstPoint = lowPoint + complement * (highPoint - lowPoint);
			firstKnown = false;
			pendingIsFirst = true;
		} else {
			lowPoint = firstPoint;
			lowValue = firstValue;
			hasLowValue = true;
			firstPoint = secondPoint;
			firstValue = secondValue;
			firstKnown = true;
			secondPoint = lowPoint + inversePhi * (highPoint - lowPoint);
			secondKnown = false;
			pendingIsFirst = false;
		}
		lastUp = !keepLeft;

		if (highPoint - lowPoint <= toleranceLimit || !(firstPoint < secondPoint)) {
			Finish();
		}
	}
};


}
