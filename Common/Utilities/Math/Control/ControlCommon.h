#pragma once
#include <Utilities/Math/Motion/RateKernel.h>
#include <Utilities/Math/Signal/Range.h>
#include <algorithm>


// The parts that the control blocks share: the field of a module that is not chosen, the finite test, and the output stage of a block
// (the output limits, then the output rate limit). The blocks differ in their state and their laws, not in these.
namespace Control {


// The field of a module that is not chosen: it has no value, and it takes no space.
struct NoState {
};


// True for a value that is neither a NaN nor an infinity: x - x is zero only for a finite x.
template<typename F>
constexpr bool IsFinite(F value) {
	return value - value == F(0);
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
