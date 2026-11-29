// expect: FOC: Zero needs AbsoluteSensor
#include <Utilities/Math/FOC/Loop.h>


using ZeroWithoutSensor = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().Zero(0.1f).VoltageMode().SinePwm();
}>;

ZeroWithoutSensor loop;
