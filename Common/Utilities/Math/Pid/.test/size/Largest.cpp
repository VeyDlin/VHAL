#include <Utilities/Math/Pid/Controller.h>


// Every module of the builder at once, at a variable rate: the largest configuration the controller can hold.
using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.DerivativeFilter(50.0f)
		.DerivativeOnMeasurement()
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(50.0f)
		.IntegratorLimits(-5.0f, 5.0f)
		.BackCalculation(0.5f)
		.Feedforward()
		.Inverted()
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.Tracking()
		.Settled(-0.1f, 0.1f, 0.5f)
		.Unsettled(-0.5f, 0.5f, 0.3f)
		.GainSchedule(Pid::Table<float, 3>{{
			{0.0f, 1.0f, 0.1f, 0.0f},
			{50.0f, 2.0f, 0.2f, 0.0f},
			{100.0f, 3.0f, 0.3f, 0.0f}
		}})
		.Freezable()
		.TrackError()
		.VariableRate();
}>;


PidController pid;


void OnSettled(PidController& self) {
	(void)self;
}


int SizeRun(int step) {
	if (step == 0) {
		pid.SetSettledHandler(PidController::Handler::Bind<&OnSettled>());
	}
	pid.SetFeedforward(0.0f);
	pid.SetScheduleValue(40.0f);
	pid.SetSamplingFrequency(1000);
	pid.SetFrozen(false).SetTracking(false, 0.0f);
	pid.SetReference(static_cast<float>(step)).SetFeedback(0.25f).Resolve();
	return static_cast<int>(pid.Get() + pid.GetLastError());
}
