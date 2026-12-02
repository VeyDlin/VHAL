// The parabolic vertex of three points, in double precision, Cortex-M4 with soft float (the FPU is not used). The probe fits the parabola
// through three points made from the inputs, so the compiler keeps the run and the result.
#include <Utilities/Math/Tuning/Extremum/Parabola.h>


float SizeRun(float target, float dt) {
	const double x = static_cast<double>(dt);
	const double y = static_cast<double>(target);
	return static_cast<float>(Tuning::ParabolicVertex<double>::Fit(0.0, y, x, y * x, 2.0 * x, y + x).vertex);
}
