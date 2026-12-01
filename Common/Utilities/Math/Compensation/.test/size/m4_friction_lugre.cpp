// Friction compensation with the LuGre bristle (Coulomb, viscous, the Stribeck curve, the bristle state, a 1 kHz tick), Cortex-M4 with
// the single-precision FPU.
#include <Utilities/Math/Compensation/Friction/Friction.h>


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Viscous(0.4f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, 632.4555f)
		.FixedRate(1000);
}>;


float SizeRun(float target, float dt) {
	Friction friction;
	return friction.Compensate(target) + dt;
}
