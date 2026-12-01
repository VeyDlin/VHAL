// Friction compensation, smallest configuration (Coulomb only), Cortex-M0+ (no FPU: the soft float library).
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f);
}>;


float SizeRun(float target, float dt) {
	Friction friction;
	return friction.Compensate(target) + dt;
}
