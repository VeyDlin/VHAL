#include <Utilities/Math/FOC/Loop.h>


// The smallest loop in float with the FastTrig option: no library sine or cosine.
using Smallest = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).FastTrig().VoltageMode().SinePwm();
}>;


Smallest loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(static_cast<float>(step) * 0.25f).SetCommand(0.25f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
