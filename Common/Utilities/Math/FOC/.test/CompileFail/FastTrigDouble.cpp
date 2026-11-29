// expect: FOC: FastTrig needs a float loop
#include <Utilities/Math/FOC/Loop.h>


// FastTrig is for float exactly: a double loop has the library sine, and FastSin would round to float.
using FastTrigDouble = FOC::Loop<+[] {
	return FOC::LoopBuilder<double>().AbsoluteSensor(4).FastTrig().VoltageMode().SinePwm();
}>;

FastTrigDouble loop;
