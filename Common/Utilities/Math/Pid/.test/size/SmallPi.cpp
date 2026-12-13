#include <Utilities/Math/Pid/Controller.h>


// The smallest PI: a proportional and an integral term at a fixed rate.
using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(0.5f).Integral(10.0f).FixedRate(1000);
}>;


PidController pid;


int SizeRun(int step) {
	pid.SetReference(static_cast<float>(step)).SetFeedback(0.25f).Resolve();
	return static_cast<int>(pid.Get());
}
