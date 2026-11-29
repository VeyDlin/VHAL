// expect: has no member named 'SetZeroOffset'
#include <Utilities/Math/FOC/Loop.h>


// A loop without Zero has no SetZeroOffset: the setter comes from the configured module.
using NoZero = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
}>;


void Setup() {
	NoZero loop;
	loop.SetZeroOffset(0.1f);
}
