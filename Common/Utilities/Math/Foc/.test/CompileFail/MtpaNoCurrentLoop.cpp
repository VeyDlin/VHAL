// expect: FOC: Mtpa needs CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


using Voltage = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().Mtpa(0.1, 0.02, 0.03);
}>;

Voltage loop;
