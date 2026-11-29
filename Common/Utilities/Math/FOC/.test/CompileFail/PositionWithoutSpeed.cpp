// expect: FOC: Position needs SpeedLoop or SpeedScale
#include <Utilities/Math/FOC/Loop.h>


using Pid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(1024);
}>;

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().template Position<Pid>(4);
}>;

Servo loop;
