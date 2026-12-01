#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <concepts>


// The run-time setters of the control blocks: the types a setter takes, the check that a value fits the number type, the conversion
// of a value once it is checked, and the state of a freezable loop.
namespace Setters {


// A value a setter takes. A float, or the number type itself, is taken by every setter. A double is taken only by a float or double
// controller, where it is converted and checked against the range of the number type. An IQ setter takes a float or the IQ itself:
// a double is not a run-time value on an IQ path (IQ.h), so it is refused here, at the requires clause.
template<typename F, typename Type>
concept SetterValue = std::same_as<F, Type> || std::same_as<F, float> || (std::floating_point<F> && !IQType<Type>);


// True when a setter's value fits the number type. A value of the number type always does. An IQ type is checked on the float the
// conversion takes (IQ::FromFloat): its raw range is -2^31 to 2^31 - 1, so a positive value must be below 2^(31 - Q), and a
// negative value may reach -2^(31 - Q).
template<typename Type, typename F>
constexpr bool ValueFits(F value) {
	if constexpr (std::floating_point<F> && IQType<Type>) {
		const float converted = static_cast<float>(value);
		const float limit = static_cast<float>(NumberRange<Type>::maxAbs);
		return converted < limit && converted >= -limit;
	} else if constexpr (std::floating_point<F>) {
		F magnitude = value < F(0) ? -value : value;
		return static_cast<double>(magnitude) <= NumberRange<Type>::maxAbs;
	} else {
		return true;
	}
}


// A setter's value converted to the number type. The caller has checked that it fits.
template<typename Type, typename F>
constexpr Type ToNumber(F value) {
	if constexpr (std::floating_point<F>) {
		return RealFrom<Type>(value);
	} else {
		return value;
	}
}


// The state of a freezable loop: a frozen loop keeps its output and its state until it is thawed.
struct FreezeState {
	bool frozen = false;
};


}
