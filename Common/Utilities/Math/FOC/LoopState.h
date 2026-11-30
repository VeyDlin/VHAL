#pragma once
#include <Utilities/Math/IQMath/IQ.h>


namespace FOC {


// The signals of one tick that every loop has: the electrical angle from the angle source, the voltage vector from the torque
// path, and the duties from the modulator. The module-owned inputs and state are in the modules' data, not here.
template<RealType T>
struct LoopState {
	T theta = T(0);                       // electrical angle, turns in [0, 1)
	T vd = T(0);                          // d-axis voltage, per unit of the bus
	T vq = T(0);                          // q-axis voltage, per unit of the bus
	T duty[3] = {T(0.5), T(0.5), T(0.5)}; // duty cycles of the three phases, in [0, 1]
	bool running = true;                  // false while the loop is stopped: the duties stay at 0.5
};


// The angle of an angle source when the loop has a handover: the source writes its own angle here, and the handover joins the two
// sources into state.theta. Without a handover the source writes state.theta and the field is absent.
template<RealType T, bool Handed>
struct AngleField {
	T angle = T(0); // the source's electrical angle of this tick, turns in [0, 1)
};


template<RealType T>
struct AngleField<T, false> {
};


// The result of a tick: the three duty cycles, each in [0, 1].
template<RealType T>
struct LoopOut {
	T duty[3] = {T(0.5), T(0.5), T(0.5)};
};


// A change of an angle in turns, wrapped to [-1/2, 1/2): the difference of two electrical angles is the speed of the tick.
template<RealType T>
constexpr T WrapTurns(T turns) {
	if (turns > T(0.5)) {
		return turns - T(1);
	}
	if (turns < T(-0.5)) {
		return turns + T(1);
	}
	return turns;
}


// A double rounded to the number type once: a float or double is the cast, and an IQ takes the nearest raw value of the double.
template<RealType T>
constexpr T RoundOnce(double value) {
	if constexpr (IQType<T>) {
		return T::FromRaw(IQDetail::RealToRaw(value * static_cast<double>(T::one)));
	} else {
		return static_cast<T>(value);
	}
}


// The value of T as a double, for the builder's checks and the run-time bounds: exact for a float, and the raw value over 2^Q for an IQ.
template<RealType T>
constexpr double RealValue(T value) {
	if constexpr (IQType<T>) {
		return static_cast<double>(value.raw) / static_cast<double>(T::one);
	} else {
		return static_cast<double>(value);
	}
}


// The product of two values of T, rounded once: a wide product for an IQ (no intermediate saturates), the plain product for a float.
template<RealType T>
constexpr T RealProduct(T a, T b) {
	if constexpr (IQType<T>) {
		return T::FromWide(a.WideMultiply(b));
	} else {
		return a * b;
	}
}


}
