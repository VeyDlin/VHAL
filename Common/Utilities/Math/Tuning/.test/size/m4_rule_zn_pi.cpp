// The tuning rule, the typical configuration (Ziegler-Nichols PI), Cortex-M4 with the single-precision FPU.
#include <Utilities/Math/Tuning/Rule.h>


float SizeRun(float target, float dt) {
	Tuning::Gains<float, Tuning::Form::PI> gains = Tuning::Rule::ZieglerNichols<float, Tuning::Form::PI>(target, dt);
	return gains.proportional + gains.integral;
}
