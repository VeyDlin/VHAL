// expect: FOC: CurrentSense is given twice
#include <Utilities/Math/Foc/Loop.h>


using DoubleCurrentSense = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().CurrentSense().CurrentSense();
}>;

DoubleCurrentSense loop;
