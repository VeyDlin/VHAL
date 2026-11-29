// expect: FOC: Decoupling needs CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


using NoLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().Decoupling(1e-3, 1e-3, 0.01, 16384.0, 24.0);
}>;

NoLoop loop;
