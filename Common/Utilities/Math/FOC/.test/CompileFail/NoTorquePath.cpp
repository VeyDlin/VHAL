// expect: FOC: one torque path: VoltageMode or CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


using NoTorque = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).SinePwm();
}>;

NoTorque loop;
