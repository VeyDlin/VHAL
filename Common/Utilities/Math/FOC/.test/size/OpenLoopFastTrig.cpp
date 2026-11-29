#include <Utilities/Math/FOC/Loop.h>


// An open loop in float with the FastTrig option: the frequency is integrated, and no library sine or cosine is linked.
using Open = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).FastTrig().VoltageMode().SinePwm();
}>;


Open loop;


int SizeRun(int step) {
	loop.SetFrequency(static_cast<float>(step) * 10.0f);
	loop.SetCommand(0.25f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
