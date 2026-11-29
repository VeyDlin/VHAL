// expect: FOC: FieldWeakening needs CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


using NoCurrent = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().FieldWeakening().SinePwm();
}>;

NoCurrent loop;
