// expect: FOC: AbsoluteSensor is given twice
#include <Utilities/Math/FOC/Loop.h>


using TwoSensors = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).AbsoluteSensor(4).VoltageMode().SinePwm();
}>;

TwoSensors loop;
