// expect: FOC: LibraryTrig needs a float loop
#include <Utilities/Math/Foc/Loop.h>


// LibraryTrig is for float exactly: a double loop always takes the library sine, so the option adds nothing to it.
using LibraryTrigDouble = Foc::Loop<+[] {
	return Foc::LoopBuilder<double>().AbsoluteSensor(4).LibraryTrig().VoltageMode().SinePwm();
}>;

LibraryTrigDouble loop;
