// expect: FOC: the bus voltage must be positive
#include <Utilities/Math/FOC/Loop.h>


using NegativeBus = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(-24.0f);
}>;

NegativeBus loop;
