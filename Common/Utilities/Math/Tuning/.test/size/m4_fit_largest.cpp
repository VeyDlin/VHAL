// The least-squares step fit, the largest configuration (4096 samples, a 64 by 64 grid, a noise filter, float), Cortex-M4 with the
// single-precision FPU. The probe pushes a ramp of the outputs until the fit is done, and reads the gain, so the compiler keeps the run and
// the result.
#include <Utilities/Math/Tuning/Model/StepFitter.h>


using Fit = Tuning::StepFitter<+[] {
	return Tuning::StepFitterBuilder<float>()
		.FixedRate(1000)
		.Filter(20.0f)
		.Samples(4096)
		.Grid(64, 64);
}>;


float SizeRun(float target, float dt) {
	static Fit fit;
	for (uint32 index = 0; index < 4096 + 64 * 64; ++index) {
		fit.Step(target * static_cast<float>(index) * dt);
	}

	return fit.State() == Tuning::StepFitState::done ? fit.Model().gain : dt;
}
