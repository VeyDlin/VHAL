// expect: FOC: OpenLoop needs a sample rate of at least 1 Hz
#include <Utilities/Math/Foc/Loop.h>


using ZeroRate = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().OpenLoop(0).VoltageMode().SinePwm();
}>;

ZeroRate loop;
