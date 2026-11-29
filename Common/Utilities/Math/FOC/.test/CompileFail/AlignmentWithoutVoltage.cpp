// expect: FOC: Alignment needs VoltageMode
#include <Utilities/Math/FOC/Loop.h>


// The alignment holds the vector through the voltage path; a loop without one has no vector to hold.
using NoPath = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100).SinePwm();
}>;

NoPath loop;
