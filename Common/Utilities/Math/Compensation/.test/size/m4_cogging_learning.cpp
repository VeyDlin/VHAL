// Anti-cogging table, the largest configuration (64 points and the learning mode), Cortex-M4 with the single-precision FPU.
// The probe runs one learning visit, so the learning code is in the image.
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


using Cogging = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(64).Table().Learning(0.1f, 0.5f);
}>;


float SizeRun(float target, float dt) {
	static Cogging cogging;
	cogging.StartLearning();
	cogging.Learn(target, dt);
	cogging.StopLearning();
	return cogging.Torque(target) + dt;
}
