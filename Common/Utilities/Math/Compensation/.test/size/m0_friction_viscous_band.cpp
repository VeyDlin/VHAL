// Friction compensation, the largest configuration of this build (Coulomb, viscous and band), Cortex-M0+ (no FPU: the soft float library).
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Viscous(0.002f).Band(1.0e-3f);
}>;


float SizeRun(float target, float dt) {
	Friction friction;
	return friction.Compensate(target) + dt;
}
