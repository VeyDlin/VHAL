// expect: FOC: one angle source
#include <Utilities/Math/FOC/Loop.h>


// An absolute sensor and a resolver are two angle sources: the loop takes one.
using TwoAngleSources = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).ResolverAngle(4, 4096).VoltageMode().SinePwm();
}>;

TwoAngleSources loop;
