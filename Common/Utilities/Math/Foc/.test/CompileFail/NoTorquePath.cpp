// expect: FOC: one torque path: VoltageMode or CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


using NoTorque = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).SinePwm();
}>;

NoTorque loop;
