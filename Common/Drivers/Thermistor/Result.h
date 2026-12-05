#pragma once
#include <Utilities/DataTypes.h>
#include <cstdlib>
#include <limits>


// The parts of the thermistor module share one result type and one fault list. The result is constexpr: a curve or a divider can
// be evaluated in a constant expression, which a threshold needs. A result that is an error has no value: reading the value of one
// stops the program, and in a constant expression it does not compile.
namespace Thermistor {


enum class Fault : uint8 {
	none,
	outOfRange,
	open,
	shorted,
	zeroReference,
	invalidInput
};


// The value of an error result is not readable. In a constant expression this call is not constant, so the expression that reads
// the value does not compile; at run time it stops the program instead of returning a value that looks valid.
[[noreturn]] inline void ResultHasNoValue() {
	std::abort();
}


template<typename Type>
class Result {
private:
	Type value;
	Fault fault;


public:
	constexpr Result(Type value) : value(value), fault(Fault::none) { }


	constexpr Result(Fault fault) : value(), fault(fault) { }


	constexpr bool IsOk() const {
		return fault == Fault::none;
	}


	constexpr bool IsErr() const {
		return fault != Fault::none;
	}


	constexpr explicit operator bool() const {
		return IsOk();
	}


	constexpr Fault Error() const {
		return fault;
	}


	constexpr Type Value() const {
		if (fault != Fault::none) {
			ResultHasNoValue();
		}
		return value;
	}


	constexpr Type ValueOr(Type fallback) const {
		return fault == Fault::none ? value : fallback;
	}
};


// True for either infinity, so a check that rejects an infinite resistance or reference can be written once.
template<typename Type>
constexpr bool IsInfinite(Type value) {
	return value == std::numeric_limits<Type>::infinity() || value == -std::numeric_limits<Type>::infinity();
}


}
