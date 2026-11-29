// expect: FOC: one modulator
#include <Utilities/Math/FOC/Loop.h>


using SineAndSpace = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().SpaceVector();
}>;

SineAndSpace loop;
