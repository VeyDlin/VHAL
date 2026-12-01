// Gravity compensation, the largest configuration (one link and an offset), Cortex-M4 with soft float (the FPU is not used).
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


using Gravity = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.5f, 0.1f).Offset(0.2f);
}>;


float SizeRun(float target, float dt) {
	Gravity gravity;
	return gravity.Torque(target) + dt;
}
