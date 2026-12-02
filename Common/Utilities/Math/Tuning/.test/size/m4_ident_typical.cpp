// The two-point identification, the typical configuration (150 samples, a ten-sample tail, float), Cortex-M4 with the
// single-precision FPU. The probe pushes a ramp of the inputs until the record is complete, and reads the gain. The ramp depends on the
// inputs, so the compiler keeps the run and the result.
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>


using Identifier = Tuning::StepTwoPoint<+[] {
	return Tuning::StepTwoPointBuilder<float>()
		.Step(1.0f)
		.FixedRate(10.0f)
		.Samples(150)
		.Tail(10);
}>;


float SizeRun(float target, float dt) {
	static Identifier identifier;
	for (uint32 index = 0; index < 150; ++index) {
		identifier.Push(target * static_cast<float>(index) * dt);
	}

	return identifier.State() == Tuning::StepTwoPointState::done ? identifier.Model().gain : dt;
}
