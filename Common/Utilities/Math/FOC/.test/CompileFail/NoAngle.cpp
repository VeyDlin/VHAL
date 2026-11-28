// expect: FOC: the loop needs one angle source
#include <Utilities/Math/FOC/Loop.h>


using NoAngle = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().VoltageMode().SinePwm();
}>;

NoAngle loop;
