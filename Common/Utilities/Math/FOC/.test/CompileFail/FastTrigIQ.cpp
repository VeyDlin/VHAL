// expect: FOC: FastTrig is for float
#include <Utilities/Math/FOC/Loop.h>


using FastTrigIq = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24>>().AbsoluteSensor(4).FastTrig().VoltageMode().SinePwm();
}>;

FastTrigIq loop;
