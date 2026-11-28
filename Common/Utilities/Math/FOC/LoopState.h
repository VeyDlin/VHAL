#pragma once
#include <Utilities/Math/IQMath/IQ.h>


namespace FOC {


// The values the modules pass along in one tick of a loop. The angles are in turns, the voltages and duties per unit of the
// bus. An angle source writes theta, a torque path writes vd and vq, and the modulator writes the duties.
template<RealType T>
struct LoopState {
	T mechanical = T(0);          // mechanical angle of the shaft, turns
	T zeroOffset = T(0);          // mechanical angle at electrical angle zero, turns (the zero of the angle source)
	T command = T(0);             // torque command, per unit of the bus
	T theta = T(0);               // electrical angle, turns in [0, 1)
	T vd = T(0);                  // d-axis voltage, per unit of the bus
	T vq = T(0);                  // q-axis voltage, per unit of the bus
	T duty[3] = {T(0.5), T(0.5), T(0.5)}; // duty cycles of the three phases, in [0, 1]
	bool running = true;          // false while the loop is stopped: the duties stay at 0.5
};


// The result of a tick: the three duty cycles, each in [0, 1].
template<RealType T>
struct LoopOut {
	T duty[3] = {T(0.5), T(0.5), T(0.5)};
};


}
