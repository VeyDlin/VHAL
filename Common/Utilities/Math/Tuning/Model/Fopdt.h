#pragma once
#include <VHAL.h>
#include <concepts>


namespace Tuning {


// A first-order plus dead time model: the static gain, the time constant and the dead time, in the units of the step that gives it.
template<std::floating_point RealType>
struct Fopdt {
	RealType gain;
	RealType timeConstant;
	RealType deadTime;

	constexpr Fopdt(RealType setGain, RealType setTimeConstant, RealType setDeadTime):
		gain(setGain),
		timeConstant(setTimeConstant),
		deadTime(setDeadTime) {
		SystemAssert(gain > RealType(0));
		SystemAssert(timeConstant > RealType(0));
		SystemAssert(deadTime >= RealType(0));
	}
};


}
