// expect: FOC: LibraryTrig needs a float loop
#include <Utilities/Math/Foc/Loop.h>


// LibraryTrig is for float exactly: an IQ loop takes its table, so the option has no meaning for it.
using LibraryTrigIq = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24>>().AbsoluteSensor(4).LibraryTrig().VoltageMode().SinePwm();
}>;

LibraryTrigIq loop;
