// expect: FOC: Zero needs AbsoluteSensor
#include <Utilities/Math/Foc/Loop.h>


using ZeroWithoutSensor = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().Zero(0.1f).VoltageMode().SinePwm();
}>;

ZeroWithoutSensor loop;
