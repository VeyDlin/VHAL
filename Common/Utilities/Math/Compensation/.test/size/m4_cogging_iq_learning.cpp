// Anti-cogging table in IQ<20>, the largest configuration (64 points and the learning mode), Cortex-M4 with the single-precision FPU.
// The probe runs one learning visit, so the learning code is in the image.
#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/IQMath/IQ.h>


using Cogging = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<IQ<20>>().Points(64).Table().Learning(0.1, 0.5);
}>;


float SizeRun(float target, float dt) {
	static Cogging cogging;
	cogging.StartLearning();
	cogging.Learn(IQ<20>::FromFloat(target), IQ<20>::FromFloat(dt));
	cogging.StopLearning();
	return cogging.Torque(IQ<20>::FromFloat(target)).ToFloat() + dt;
}
