// One tick of the extremum seeker in single precision, Cortex-M4 with the single-precision FPU: the probe, the report and the estimate.
// The probe takes the target and the step as inputs, so the compiler keeps the run and the result.
#include <Utilities/Math/Tuning/Extremum/Seeking.h>


namespace {


using Seeker = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;


}


float SizeRun(float target, float dt) {
	static Seeker seeker;
	const float probe = seeker.Input();
	seeker.Update(target - probe * probe + dt);
	return seeker.Estimate() + probe;
}
