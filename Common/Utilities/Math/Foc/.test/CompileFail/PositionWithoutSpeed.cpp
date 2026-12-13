// expect: FOC: Position needs SpeedLoop or SpeedScale
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(1024);
}>;

using Servo = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().template Position<PidController>(4);
}>;

Servo loop;
