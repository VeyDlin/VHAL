#pragma once
#include <Utilities/Math/Motion/RateKernel.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/Signal/Range.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cmath>
#include <cstdint>


// The parts that the control blocks share: the field of a module that is not chosen, the finite test, and the output stage of a block
// (the output limits, then the output rate limit). The blocks differ in their state and their laws, not in these.
namespace Control {


// The field of a module that is not chosen: it has no value, and it takes no space.
struct NoState {
};


// True for a value that is neither a NaN nor an infinity. std::isfinite is used because x - x of an infinity is not a constant
// expression, so a compile-time check of an infinity would fail with no message of its own.
template<typename F>
constexpr bool IsFinite(F value) {
	return std::isfinite(value);
}


// The tick period h in seconds, the inverse of the tick rate in hertz. The rate is positive (the builders refuse zero).
template<typename Type>
constexpr Type TickPeriod(std::uint32_t hertz) {
	return Type(1) / static_cast<Type>(hertz);
}


// The refusals of a setter of one value, in the order the blocks share: a NaN, an infinity or a value that fails the caller's test
// (wellFormed) is invalidParameter; a value that does not fit the number type is outOfRange; otherwise ok.
template<typename Type, typename F>
constexpr ResultStatus CheckSetterValue(F value, bool wellFormed) {
	if (!IsFinite(value) || !wellFormed) {
		return ResultStatus::invalidParameter;
	}
	if (!Setters::ValueFits<Type>(value)) {
		return ResultStatus::outOfRange;
	}
	return ResultStatus::ok;
}


// Stores a positive value (a rate, a clamp) in the target: the refusals of CheckSetterValue, then the value as the number type.
template<typename Type, typename F>
constexpr ResultStatus StorePositive(F value, Type& target) {
	if (const ResultStatus status = CheckSetterValue<Type>(value, value > F(0)); status != ResultStatus::ok) {
		return status;
	}

	target = Setters::ToNumber<Type>(value);
	return ResultStatus::ok;
}


// Stores an output range from two values: a NaN or an infinity, or a minimum above the maximum, is invalidParameter; a bound that does
// not fit the number type is outOfRange. The target keeps its old values in each refusal.
template<typename Type, typename F>
constexpr ResultStatus StoreLimits(F minimum, F maximum, Signal::Range<Type>& target) {
	if (!IsFinite(minimum) || !IsFinite(maximum)) {
		return ResultStatus::invalidParameter;
	}
	if (!Setters::ValueFits<Type>(minimum) || !Setters::ValueFits<Type>(maximum)) {
		return ResultStatus::outOfRange;
	}

	const Type low = Setters::ToNumber<Type>(minimum);
	const Type high = Setters::ToNumber<Type>(maximum);
	if (!(low <= high)) {
		return ResultStatus::invalidParameter;
	}

	target.minimum = low;
	target.maximum = high;
	return ResultStatus::ok;
}


// The state of an output rate limit: the largest change per second, and the output of the previous tick.
template<typename Type>
struct OutputRateState {
	Type limit{};
	Type previous{};
};


// The command held in the output limits.
template<typename Type>
constexpr Type HoldInLimits(Type command, const Signal::Range<Type>& limits) {
	return std::clamp(command, limits.minimum, limits.maximum);
}


// The output moved at most rate * period from the previous output. The result becomes the previous output.
template<typename Type>
constexpr Type MoveAtRate(Type output, OutputRateState<Type>& rate, Type period) {
	const Type step = rate.limit * period;
	const Type applied = Motion::MoveToward<Type>(rate.previous, output, step, step);

	rate.previous = applied;
	return applied;
}


}
