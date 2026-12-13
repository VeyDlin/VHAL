// expect: FOC: Alignment current needs CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


using Servo = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).Alignment(100, 0.5f).VoltageMode().SinePwm();
}>;

Servo loop;
