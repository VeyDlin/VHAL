// expect: FOC: Handover needs a positional speed PI with Integral and Tracking
#include <Utilities/Math/Foc/Loop.h>


using Current = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(0.5f).FixedRate(20000);
}>;

// A positional speed PI without Tracking: the handover has no way to hold the speed output at the start current.
using Speed = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(0.2f).Integral(0.5f).FixedRate(500);
}>;

using Drive = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().OpenLoop(20000).AbsoluteSensor(4)
		.Handover(Foc::HandoverConfig{.startCurrent = 0.2, .acceleration = 400.0, .handoverSpeed = 20.0, .speedTolerance = 4.0,
			.measureRatio = 20, .agreeTicks = 5, .joinTicks = 200, .timeoutTicks = 3000})
		.CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Speed>(40).SinePwm();
}>;

Drive loop;
