#include <Utilities/Math/Pid/Controller.h>


// A PI with an integrator limit, output limits and an output rate limit, at a fixed rate: the shape of a current loop.
using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>()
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
