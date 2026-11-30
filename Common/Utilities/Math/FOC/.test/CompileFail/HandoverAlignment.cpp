// expect: FOC: Alignment and Handover are two start procedures: use one
#include <Utilities/Math/FOC/Loop.h>


using Current = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).FixedRate(20000);
}>;

// The alignment and the handover both hold the references and set the angle at start: a loop takes one of them.
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).AbsoluteSensor(4).Alignment(100, 0.2f)
		.Handover(FOC::HandoverConfig{.startCurrent = 0.2, .acceleration = 400.0, .handoverSpeed = 20.0, .speedTolerance = 4.0,
			.measureRatio = 20, .agreeTicks = 5, .joinTicks = 200, .timeoutTicks = 3000})
		.CurrentSense().template CurrentLoop<Current, Current>().SinePwm();
}>;

Drive loop;
