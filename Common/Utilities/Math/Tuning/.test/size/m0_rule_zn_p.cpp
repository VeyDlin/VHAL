// The tuning rule, the smallest configuration (Ziegler-Nichols proportional only), Cortex-M0+ with soft float.
#include <Utilities/Math/Tuning/Rule.h>


float SizeRun(float target, float dt) {
	return Tuning::Rule::ZieglerNichols<float, Tuning::Form::P>(target, dt).proportional;
}
