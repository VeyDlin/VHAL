// The least-squares step fit, the smallest configuration (200 samples, a 16 by 16 grid, no filter, float), Cortex-M4 with the
// single-precision FPU. The probe pushes a ramp of the outputs until the fit is done, and reads the gain, so the compiler keeps the run and
// the result.
#include <Utilities/Math/Tuning/Model/StepFitter.h>


using Fit = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Samples(200)
		.Grid(16, 16);
}>;


float SizeRun(float target, float dt) {
	static Fit fit;
	for (uint32 index = 0; index < 456; ++index) {
		fit.Step(target * static_cast<float>(index) * dt);
	}

	return fit.State() == Tuning::StepFitState::done ? fit.Model().gain : dt;
}
