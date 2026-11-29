// expect: FOC: Mtpa needs CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


using Voltage = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().Mtpa(0.1, 0.02, 0.03);
}>;

Voltage loop;
