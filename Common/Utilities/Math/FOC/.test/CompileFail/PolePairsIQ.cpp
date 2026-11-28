// expect: FOC: AbsoluteSensor pole pairs must be below 2^(31 - Q)
#include <Utilities/Math/FOC/Loop.h>


using TooManyPoles = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24>>().AbsoluteSensor(200).VoltageMode().SinePwm();
}>;

TooManyPoles loop;
