// Applying a rule's proportional and integral gains to a float PI controller, Cortex-M4 with the single-precision FPU. The controller has no
// derivative module, so the probe carries the PI form alone. The probe applies the gains and runs one step, so the compiler keeps the
// calls and the result.
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>


using Tuned = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.FixedRate(1000);
}>;


float SizeRun(float target, float dt) {
	static Tuned tuned;
	Tuning::Gains<float, Tuning::Form::PI> gains;
	gains.proportional = target;
	gains.integral = dt;
	static_cast<void>(Tuning::ApplyGains(tuned, gains));
	tuned.SetReference(target).SetFeedback(dt).Resolve();
	return tuned.Get();
}
