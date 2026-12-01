#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Finite.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cmath>
#include <concepts>


namespace Tuning {


// The configuration of a perturb-and-observe climber. The builder accepts its calls in any order, and HillClimber checks the finished
// configuration. A call given twice is refused. AdaptiveStep is a module: without it the step is fixed.
template<std::floating_point T>
class HillClimberBuilder {
public:
	using Real = T;


private:
	T startValue = T(0);
	T stepValue = T(0);
	T growValue = T(1);
	T shrinkValue = T(1);
	T minStepValue = T(0);
	T maxStepValue = T(0);
	bool hasStart = false;
	bool hasStep = false;
	bool hasAdaptive = false;
	bool startRepeated = false;
	bool stepRepeated = false;
	bool adaptiveRepeated = false;


public:
	// The point the climber starts from. Its objective is measured first.
	constexpr HillClimberBuilder& Start(T start) {
		startRepeated = startRepeated || hasStart;
		startValue = start;
		hasStart = true;
		return *this;
	}


	// The step of the first move. With AdaptiveStep it is the step before the first decision.
	constexpr HillClimberBuilder& Step(T step) {
		stepRepeated = stepRepeated || hasStep;
		stepValue = step;
		hasStep = true;
		return *this;
	}


	// The step grows by Grow after an improvement and shrinks by Shrink after a reversal, within MinStep and MaxStep.
	constexpr HillClimberBuilder& AdaptiveStep(T grow, T shrink, T minStep, T maxStep) {
		adaptiveRepeated = adaptiveRepeated || hasAdaptive;
		growValue = grow;
		shrinkValue = shrink;
		minStepValue = minStep;
		maxStepValue = maxStep;
		hasAdaptive = true;
		return *this;
	}


	constexpr bool HasStart() const {
		return hasStart;
	}


	constexpr bool HasStep() const {
		return hasStep;
	}


	constexpr bool HasAdaptive() const {
		return hasAdaptive;
	}


	constexpr bool StartRepeated() const {
		return startRepeated;
	}


	constexpr bool StepRepeated() const {
		return stepRepeated;
	}


	constexpr bool AdaptiveRepeated() const {
		return adaptiveRepeated;
	}


	constexpr T StartValue() const {
		return startValue;
	}


	constexpr T StepValue() const {
		return stepValue;
	}


	constexpr T GrowValue() const {
		return growValue;
	}


	constexpr T ShrinkValue() const {
		return shrinkValue;
	}


	constexpr T MinStepValue() const {
		return minStepValue;
	}


	constexpr T MaxStepValue() const {
		return maxStepValue;
	}
};


template<typename Builder>
concept HillClimberBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, HillClimberBuilder<typename Builder::Real>>;


// The perturb-and-observe climber for a maximum, as a non-blocking stepper. Request returns the point to apply and Report takes the
// objective measured there. The first point is the start. Each later candidate is one step from the current point, in the current
// direction. An improvement moves the climber onto the candidate and keeps the direction. A reversal keeps the climber where it is and
// flips the direction. With AdaptiveStep an improvement grows the step and a reversal shrinks it, within the limits. A report that is not
// finite, or one without a request, is refused with invalidParameter, and the climber does not move. The climber never stops.
template<auto Make>
requires HillClimberBuilderType<decltype(Make())>
class HillClimber {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasStart = config.HasStart();
	static constexpr bool hasStep = config.HasStep();
	static constexpr bool adaptive = config.HasAdaptive();
	static constexpr Real startLimit = config.StartValue();
	static constexpr Real stepLimit = config.StepValue();
	static constexpr Real growLimit = config.GrowValue();
	static constexpr Real shrinkLimit = config.ShrinkValue();
	static constexpr Real minStepLimit = config.MinStepValue();
	static constexpr Real maxStepLimit = config.MaxStepValue();

	static_assert(hasStart, "HillClimber: give a Start");
	static_assert(hasStep, "HillClimber: give a Step");
	static_assert(!config.StartRepeated(), "HillClimber: give Start once");
	static_assert(!config.StepRepeated(), "HillClimber: give Step once");
	static_assert(!config.AdaptiveRepeated(), "HillClimber: give AdaptiveStep once");
	static_assert(!hasStart || IsFinite(startLimit), "HillClimber: the start must be finite");
	static_assert(!hasStep || (IsFinite(stepLimit) && stepLimit > Real(0)), "HillClimber: the step must be positive");
	static_assert(!adaptive || growLimit > Real(1), "HillClimber: AdaptiveStep needs Grow above one");
	static_assert(!adaptive || (shrinkLimit > Real(0) && shrinkLimit < Real(1)),
		"HillClimber: AdaptiveStep needs Shrink in the open interval from zero to one");
	static_assert(!adaptive || growLimit * shrinkLimit < Real(1),
		"HillClimber: AdaptiveStep needs Grow times Shrink below one, so the step settles at the peak");
	static_assert(!adaptive || (minStepLimit > Real(0) && minStepLimit <= maxStepLimit),
		"HillClimber: AdaptiveStep needs 0 < MinStep <= MaxStep");
	static_assert(!adaptive || (stepLimit >= minStepLimit && stepLimit <= maxStepLimit),
		"HillClimber: the step must lie between MinStep and MaxStep");

	Real current = startLimit;
	Real candidate = startLimit;
	Real currentValue = Real(0);
	Real step = stepLimit;
	bool hasValue = false;
	bool awaiting = false;
	bool forward = true;


public:
	// The point to apply. It stays the same until it is reported.
	Real Request() {
		awaiting = true;
		if (!hasValue) {
			candidate = current;
		} else if (forward) {
			candidate = current + step;
		} else {
			candidate = current - step;
		}
		return candidate;
	}


	// The objective measured at the requested point.
	ResultStatus Report(Real value) {
		if (!awaiting || !IsFinite(value)) {
			return ResultStatus::invalidParameter;
		}

		awaiting = false;
		if (!hasValue) {
			currentValue = value;
			hasValue = true;
			return ResultStatus::ok;
		}

		if (value > currentValue) {
			current = candidate;
			currentValue = value;
			if constexpr (adaptive) {
				step = std::min(step * growLimit, maxStepLimit);
			}
			return ResultStatus::ok;
		}

		forward = !forward;
		if constexpr (adaptive) {
			step = std::max(step * shrinkLimit, minStepLimit);
		}
		return ResultStatus::ok;
	}


	// The best point measured so far, the point the climber stands on. Before the start is measured it is the start.
	Real Position() const {
		return current;
	}


	// The objective at Position().
	Real Value() const {
		return currentValue;
	}


	// The step of the next candidate.
	Real StepSize() const {
		return step;
	}
};


}
