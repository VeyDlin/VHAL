// expect: FOC: Decoupling needs CurrentLoop
#include <Utilities/Math/Foc/Loop.h>


using NoLoop = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().Decoupling(1e-3, 1e-3, 0.01, 16384.0, 24.0);
}>;

NoLoop loop;
