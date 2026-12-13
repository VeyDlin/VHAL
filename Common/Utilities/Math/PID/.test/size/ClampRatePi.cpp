#include <Utilities/Math/PID/Controller.h>


// A PI with an integrator limit, output limits and an output rate limit, at a fixed rate: the shape of a current loop.
using PidController = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(5.0f)
		.Integral(500.0f)
		.IntegratorLimits(-2.0f, 2.0f)
		.OutputLimits(-12.0f, 12.0f)
		.OutputRateLimit(2000.0f)
		.FixedRate(20000);
}>;


PidController pid;


int SizeRun(int step) {
	pid.SetReference(static_cast<float>(step)).SetFeedback(0.25f).Resolve();
	return static_cast<int>(pid.Get());
}
