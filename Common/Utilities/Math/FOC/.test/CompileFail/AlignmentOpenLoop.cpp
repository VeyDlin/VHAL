// expect: FOC: Alignment needs an absolute angle source
#include <Utilities/Math/FOC/Loop.h>


// An open loop has no absolute angle, so there is no zero offset to set.
using OpenAligned = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).Alignment(100).VoltageMode().SinePwm();
}>;

OpenAligned loop;
