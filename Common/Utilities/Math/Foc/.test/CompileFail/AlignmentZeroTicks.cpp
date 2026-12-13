// expect: FOC: Alignment needs at least one tick
#include <Utilities/Math/Foc/Loop.h>


using NoTicks = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).Alignment(0).VoltageMode().SinePwm();
}>;

NoTicks loop;
