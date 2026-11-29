// expect: FOC: Alignment needs at least one tick
#include <Utilities/Math/FOC/Loop.h>


using NoTicks = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(0).VoltageMode().SinePwm();
}>;

NoTicks loop;
