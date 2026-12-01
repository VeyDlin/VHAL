// Anti-cogging table, the smallest configuration (12 points, no learning), Cortex-M4 with the single-precision FPU.
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


using Cogging = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(12).Table();
}>;


float SizeRun(float target, float dt) {
	static Cogging cogging;
	cogging.SetPoint(1, dt);
	return cogging.Torque(target) + dt;
}
