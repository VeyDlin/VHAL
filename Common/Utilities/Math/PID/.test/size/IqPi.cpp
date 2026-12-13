#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>


// A PI in iq24, at a fixed rate: the form for a Cortex-M0+ without a floating-point unit.
using PidController = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(0.5f).Integral(10.0f).FixedRate(1000);
}>;


PidController pid;


int SizeRun(int step) {
	pid.SetReference(iq24::FromFloat(static_cast<float>(step))).SetFeedback(iq24::FromFloat(0.25f)).Resolve();
	return static_cast<int>(pid.Get().raw);
}
