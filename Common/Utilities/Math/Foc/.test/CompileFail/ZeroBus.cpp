// expect: FOC: the bus voltage must be positive
#include <Utilities/Math/Foc/Loop.h>


using ZeroBus = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(0.0f);
}>;

ZeroBus loop;
