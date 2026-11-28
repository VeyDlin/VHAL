// expect: PID: choose one anti-windup method
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>()
		.Integral(1.0f)
		.OutputLimits(-1.0f, 1.0f)
		.ConditionalIntegration()
		.BackCalculation(0.5f)
		.FixedRate(1000);
}>;

Bad bad;
