// expect: FOC: one modulator
#include <Utilities/Math/Foc/Loop.h>


using SineAndSpace = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().SpaceVector();
}>;

SineAndSpace loop;
