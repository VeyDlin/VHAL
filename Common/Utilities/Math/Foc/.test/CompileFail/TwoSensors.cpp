// expect: FOC: AbsoluteSensor is given twice
#include <Utilities/Math/Foc/Loop.h>


using TwoSensors = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).AbsoluteSensor(4).VoltageMode().SinePwm();
}>;

TwoSensors loop;
