// expect: FOC: SinePwm is given twice
#include <Utilities/Math/Foc/Loop.h>


using DoubleSinePwm = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().SinePwm();
}>;

DoubleSinePwm loop;
