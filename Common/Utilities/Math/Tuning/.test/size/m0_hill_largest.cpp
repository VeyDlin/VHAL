// The perturb-and-observe climber with the adaptive step, in single precision, Cortex-M0+ without an FPU (the arithmetic is soft float).
// The probe makes one request and one report per call, so the compiler keeps the run and the result.
#include <Utilities/Math/Tuning/Extremum/HillClimb.h>


using Climber = Tuning::HillClimber<+[] {
	return Tuning::HillClimberBuilder<float>()
		.Start(0.0f)
		.Step(0.05f)
		.AdaptiveStep(1.2f, 0.5f, 0.01f, 0.2f);
}>;

float SizeRun(float target, float dt) {
	Climber climber;
	for (uint32 index = 0; index < 64; index = index + 1) {
		const float probe = climber.Request();
		climber.Report(target * probe + dt);
	}
	return climber.Position() + climber.StepSize();
}
