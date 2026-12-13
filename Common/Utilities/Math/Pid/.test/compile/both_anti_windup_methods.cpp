// expect: PID: choose one anti-windup method
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.Integral(1.0f)
		.OutputLimits(-1.0f, 1.0f)
		.ConditionalIntegration()
		.BackCalculation(0.5f)
		.FixedRate(1000);
}>;

Bad bad;
