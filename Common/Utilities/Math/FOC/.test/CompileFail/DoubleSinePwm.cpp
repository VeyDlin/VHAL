// expect: FOC: SinePwm is given twice
#include <Utilities/Math/FOC/Loop.h>


using DoubleSinePwm = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().SinePwm();
}>;

DoubleSinePwm loop;
