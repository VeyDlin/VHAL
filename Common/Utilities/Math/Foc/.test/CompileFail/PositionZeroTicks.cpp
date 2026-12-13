// expect: FOC: Position needs at least one tick in a period
#include <Utilities/Math/Foc/Loop.h>


using PidController = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(1024);
}>;

using Servo = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().template Position<PidController>(0);
}>;

Servo loop;
