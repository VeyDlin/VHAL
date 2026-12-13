// expect: FOC: Handover needs a start source (OpenLoop) and a run source
#include <Utilities/Math/Foc/Loop.h>


using Current = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(0.5f).FixedRate(20000);
}>;

// Two run sources and no start source: the handover needs one of each.
using Drive = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).ResolverAngle(4, 4096)
		.Handover(Foc::HandoverConfig{.startCurrent = 0.2, .acceleration = 400.0, .handoverSpeed = 20.0, .speedTolerance = 4.0,
			.measureRatio = 20, .agreeTicks = 5, .joinTicks = 200, .timeoutTicks = 3000})
		.CurrentSense().template CurrentLoop<Current, Current>().SinePwm();
}>;

Drive loop;
