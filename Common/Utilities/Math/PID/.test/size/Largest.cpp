#include <Utilities/Math/PID/Controller.h>


// Every module of the builder at once, at a variable rate: the largest configuration the controller can hold.
using Pid = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(2.0f)
		.Integral(0.5f)
		.Derivative(0.1f)
		.DerivativeFilter(50.0f)
		.DerivativeOnMeasurement()
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(50.0f)
		.IntegratorLimits(-5.0f, 5.0f)
		.BackCalculation(0.5f)
		.SetpointWeights(0.8f, 0.2f)
		.Feedforward()
		.Inverted()
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.Tracking()
		.Settled(-0.1f, 0.1f, 0.5f)
		.Unsettled(-0.5f, 0.5f, 0.3f)
		.GainSchedule(PID::Table<float, 3>{{
			{0.0f, 1.0f, 0.1f, 0.0f},
			{50.0f, 2.0f, 0.2f, 0.0f},
			{100.0f, 3.0f, 0.3f, 0.0f}
		}})
		.Freezable()
		.TrackError()
		.VariableRate();
}>;


Pid pid;


void OnSettled(Pid& self) {
	(void)self;
}


int SizeRun(int step) {
	if (step == 0) {
		pid.SetSettledHandler(Pid::Handler::Bind<&OnSettled>());
	}
	pid.SetFeedforward(0.0f).SetScheduleValue(40.0f).SetSamplingFrequency(1000);
	pid.SetFrozen(false).SetTracking(false, 0.0f);
	pid.SetReference(static_cast<float>(step)).SetFeedback(0.25f).Resolve();
	return static_cast<int>(pid.Get() + pid.GetLastError());
}
