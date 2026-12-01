// Friction compensation with the Stribeck curve (Coulomb and the curve, no band), Cortex-M4 with the single-precision FPU.
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.015f, 1.0f, 2);
}>;


float SizeRun(float target, float dt) {
	Friction friction;
	return friction.Compensate(target) + dt;
}
