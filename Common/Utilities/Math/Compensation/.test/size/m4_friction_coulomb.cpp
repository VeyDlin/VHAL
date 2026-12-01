// Friction compensation, smallest configuration (Coulomb only), Cortex-M4 with the single-precision FPU (hard float ABI).
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f);
}>;


float SizeRun(float target, float dt) {
	Friction friction;
	return friction.Compensate(target) + dt;
}
