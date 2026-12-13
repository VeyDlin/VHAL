// expect: FOC: FieldWeakening needs CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


using NoCurrent = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().FieldWeakening().SinePwm();
}>;

NoCurrent loop;
