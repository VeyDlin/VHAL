// Gravity compensation, the smallest configuration (one link), Cortex-M0+ (no FPU, soft float).
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


using Gravity = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.5f, 0.1f);
}>;


float SizeRun(float target, float dt) {
	Gravity gravity;
	return gravity.Torque(target) + dt;
}
