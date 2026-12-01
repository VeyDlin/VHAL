// The parabolic vertex of three points, in single precision, Cortex-M4 with the single-precision FPU. The probe fits the parabola through
// three points made from the inputs, so the compiler keeps the run and the result.
#include <Utilities/Math/Tuning/Extremum/Parabola.h>


float SizeRun(float target, float dt) {
	return Tuning::ParabolicVertex<float>::Fit(0.0f, target, dt, target * dt, 2.0f * dt, target + dt).vertex;
}
