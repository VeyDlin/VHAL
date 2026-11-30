// expect: FOC: Handover needs a positional speed PI with Integral and Tracking
#include <Utilities/Math/FOC/Loop.h>


using Current = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).FixedRate(20000);
}>;

// The velocity form has no tracking (the builder refuses Velocity with Tracking), so a handover cannot hold its output.
using Speed = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.2f).Integral(0.5f).Velocity().FixedRate(500);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).AbsoluteSensor(4)
		.Handover(FOC::HandoverConfig{.startCurrent = 0.2, .acceleration = 400.0, .handoverSpeed = 20.0, .speedTolerance = 4.0,
			.measureRatio = 20, .agreeTicks = 5, .joinTicks = 200, .timeoutTicks = 3000})
		.CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Speed>(40).SinePwm();
}>;

Drive loop;
