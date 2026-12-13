// expect: FOC: the bus voltage must be positive
#include <Utilities/Math/Foc/Loop.h>


using NegativeBus = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(-24.0f);
}>;

NegativeBus loop;
