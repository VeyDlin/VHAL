// expect: FOC: Alignment needs VoltageMode or CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


// The alignment holds the vector through the voltage path or the id reference of the current path; a loop with neither has nothing to hold.
using NoPath = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100).SinePwm();
}>;

NoPath loop;
