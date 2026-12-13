// expect: FOC: the loop needs one angle source
#include <Utilities/Math/Foc/Loop.h>


using NoAngle = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().VoltageMode().SinePwm();
}>;

NoAngle loop;
