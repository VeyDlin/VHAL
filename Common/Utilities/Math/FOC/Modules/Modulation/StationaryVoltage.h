#pragma once
#include <Utilities/Math/FOC/TurnTrig.h>
#include <Utilities/Math/IQMath/IQ.h>


// The stationary voltages of the voltage vector (vd, vq) at the electrical angle theta, in turns: the inverse Park transformation
// alpha = vd cos theta - vq sin theta and beta = vd sin theta + vq cos theta. The modulators of the loop (SinePwm, SpaceVector)
// both take these two values. FastTrigged selects FastSin and FastCos for a float (the FastTrig option), as in TurnTrig.h.
// Holtz, "Pulsewidth modulation for electronic power conversion", Proc. IEEE 1994, and Krause et al., the inverse Park transformation.
namespace FOC {


template<RealType T, bool FastTrigged>
inline void StationaryVoltage(T vd, T vq, T theta, T& alpha, T& beta) {
	T sinTheta = TurnTrig::Sin<T, FastTrigged>(theta);
	T cosTheta = TurnTrig::Cos<T, FastTrigged>(theta);
	alpha = (vd * cosTheta) - (vq * sinTheta);
	beta = (vd * sinTheta) + (vq * cosTheta);
}


}
