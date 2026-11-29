// expect: FOC: Alignment current needs CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100, 0.5f).VoltageMode().SinePwm();
}>;

Servo loop;
