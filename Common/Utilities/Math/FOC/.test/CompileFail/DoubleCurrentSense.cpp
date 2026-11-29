// expect: FOC: CurrentSense is given twice
#include <Utilities/Math/FOC/Loop.h>


using DoubleCurrentSense = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().CurrentSense().CurrentSense();
}>;

DoubleCurrentSense loop;
