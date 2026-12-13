// expect: FOC: one angle source
#include <Utilities/Math/Foc/Loop.h>


// An absolute sensor and a resolver are two angle sources: the loop takes one.
using TwoAngleSources = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).ResolverAngle(4, 4096).VoltageMode().SinePwm();
}>;

TwoAngleSources loop;
