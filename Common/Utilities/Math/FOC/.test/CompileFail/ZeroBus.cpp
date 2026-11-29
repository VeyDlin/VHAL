// expect: FOC: the bus voltage must be positive
#include <Utilities/Math/FOC/Loop.h>


using ZeroBus = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(0.0f);
}>;

ZeroBus loop;
