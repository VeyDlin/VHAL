// expect: FOC: LibraryTrig needs a float loop
#include <Utilities/Math/FOC/Loop.h>


// LibraryTrig is for float exactly: an IQ loop takes its table, so the option has no meaning for it.
using LibraryTrigIq = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24>>().AbsoluteSensor(4).LibraryTrig().VoltageMode().SinePwm();
}>;

LibraryTrigIq loop;
