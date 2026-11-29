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


}
