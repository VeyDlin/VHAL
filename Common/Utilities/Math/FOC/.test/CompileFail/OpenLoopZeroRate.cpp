// expect: FOC: OpenLoop needs a sample rate of at least 1 Hz
#include <Utilities/Math/FOC/Loop.h>


using ZeroRate = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(0).VoltageMode().SinePwm();
}>;

ZeroRate loop;
