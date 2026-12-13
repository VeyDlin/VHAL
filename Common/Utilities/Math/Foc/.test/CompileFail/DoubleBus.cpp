// expect: FOC: BusCompensation is given twice
#include <Utilities/Math/Foc/Loop.h>


using DoubleBus = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(24.0f).BusCompensation(24.0f);
}>;

DoubleBus loop;
