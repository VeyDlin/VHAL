// The tuning rule in double, Ziegler-Nichols PID, Cortex-M4 with the single-precision FPU (double is soft-float on this part). The
// configurations of the wave use float only, so this row is the cost of the double form when it is used.
#include <Utilities/Math/Tuning/Rule.h>


float SizeRun(float target, float dt) {
	Tuning::Gains<double> gains = Tuning::Rule::ZieglerNichols<double, Tuning::Form::PID>(target, dt);
	return static_cast<float>(gains.proportional + gains.integral + gains.derivative);
}
