// expect: FOC: BusCompensation is given twice
#include <Utilities/Math/FOC/Loop.h>


using DoubleBus = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(24.0f).BusCompensation(24.0f);
}>;

DoubleBus loop;
