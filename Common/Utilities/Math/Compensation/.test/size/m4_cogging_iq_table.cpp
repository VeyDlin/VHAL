// Anti-cogging table in IQ<20>, the smallest configuration (12 points, no learning), Cortex-M4 with the single-precision FPU.
#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/IQMath/IQ.h>


using Cogging = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<IQ<20>>().Points(12).Table();
}>;


float SizeRun(float target, float dt) {
	static Cogging cogging;
	cogging.SetPoint(1, dt);
	return cogging.Torque(IQ<20>::FromFloat(target)).ToFloat() + dt;
}
