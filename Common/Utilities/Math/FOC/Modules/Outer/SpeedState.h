#pragma once
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstdint>
#include <type_traits>


// The speed of the shaft, measured from the electrical angle of the ticks. Each tick adds the wrapped change of the angle to the
// sum of the current period; the period ends after `ratio` ticks, and the sum is then the speed in turns per period. The period is
// the sampling period of the speed controller (its FixedRate), so the speed in turns per second is the sum times that rate.
//
// The first tick only sets the previous angle, so a period never counts a jump from the power-on angle. The controller, the
// reference (turns per period) and the measured speed are shared by SpeedLoop and SpeedScale.
namespace FOC {


template<RealType T, typename PidType>
struct SpeedState {
	PidType controller;
	T reference = T(0);
	T speed = T(0);
	T accumulated = T(0);
	T previous = T(0);
	uint32 counter = 0;
	bool primed = false;


	// One tick. Returns true when the period has ended: the speed is then the sum of the period, and the controller is due.
	bool Measure(T theta, uint32 ratio) {
		if (!primed) {
			previous = theta;
			primed = true;
			return false;
		}
		accumulated += WrapTurns<T>(theta - previous);
		previous = theta;
		counter++;
		if (counter < ratio) {
			return false;
		}
		speed = accumulated;
		accumulated = T(0);
		counter = 0;
		return true;
	}


	// The controller, the reference and the measurement back to their reset values.
	void Reset() {
		controller.Reset();
		reference = T(0);
		speed = T(0);
		accumulated = T(0);
		previous = T(0);
		counter = 0;
		primed = false;
	}
};


// value x numerator / rate, stored in `reference`, for a value already of the number type. An IQ takes integer arithmetic only: the
// raw value times the numerator is a 64-bit product, divided by the rate (truncated toward zero), and a quotient beyond the raw range
// of the type is outOfRange. A float or double takes the product and the quotient in T: a NaN or infinite value is invalidParameter,
// and a finite value whose product or quotient is beyond the range of T (an infinite product of finite operands) is outOfRange.
// Either keeps the previous reference on a refusal.
template<RealType T>
ResultStatus ScaledOverRate(T& reference, T value, uint32 numerator, uint32 rate) {
	if constexpr (IQType<T>) {
		int64 quotient = (static_cast<int64>(value.raw) * static_cast<int64>(numerator)) / static_cast<int64>(rate);
		if (quotient > static_cast<int64>(INT32_MAX) || quotient < static_cast<int64>(INT32_MIN)) {
			return ResultStatus::outOfRange;
		}
		reference = T::FromRaw(static_cast<int32>(quotient));
		return ResultStatus::ok;
	} else {
		if (value - value != T(0)) {
			return ResultStatus::invalidParameter;
		}
		T scaled = value * static_cast<T>(numerator) / static_cast<T>(rate);
		if (!PID::ValueFits<T>(scaled)) {
			return ResultStatus::outOfRange;
		}
		reference = scaled;
		return ResultStatus::ok;
	}
}


// A speed reference in turns per second, converted to turns per period of a controller at `rate` hertz, and stored in `reference`.
// A value that is NaN or infinite is invalidParameter, and one beyond the range of the number type is outOfRange; either keeps the
// previous reference. An IQ value takes the integer form (ScaledOverRate). A float value is divided in float for an IQ, whose range
// is far below a float's, and in T otherwise.
template<RealType T, typename F>
requires PID::SetterValue<F, T>
ResultStatus SetSpeedReference(T& reference, F turnsPerSecond, uint32 rate) {
	if constexpr (IQType<F>) {
		return ScaledOverRate<T>(reference, turnsPerSecond, 1, rate);
	} else {
		using Work = std::conditional_t<IQType<T>, float, T>;
		Work value = static_cast<Work>(turnsPerSecond);
		Work perPeriod = value / static_cast<Work>(rate);
		if (perPeriod - perPeriod != Work(0)) {
			return ResultStatus::invalidParameter;
		}
		if (!PID::ValueFits<T>(perPeriod)) {
			return ResultStatus::outOfRange;
		}
		reference = PID::ToNumber<T>(perPeriod);
		return ResultStatus::ok;
	}
}


}
