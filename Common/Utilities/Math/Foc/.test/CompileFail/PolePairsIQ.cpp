// expect: FOC: AbsoluteSensor pole pairs must be below 2^(31 - Q)
#include <Utilities/Math/Foc/Loop.h>


using TooManyPoles = Foc::Loop<+[] {
	return Foc::LoopBuilder<IQ<24>>().AbsoluteSensor(200).VoltageMode().SinePwm();
}>;

TooManyPoles loop;
