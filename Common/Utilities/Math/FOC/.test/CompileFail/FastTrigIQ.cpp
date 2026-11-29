// expect: FOC: FastTrig needs a float loop
#include <Utilities/Math/FOC/Loop.h>


using FastTrigIq = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24>>().AbsoluteSensor(4).FastTrig().VoltageMode().SinePwm();
}>;

FastTrigIq loop;
