#include <Utilities/Math/Foc/Loop.h>


// The smallest loop in float: the sine and cosine of Math/Trig.h (the default), with no library sine or cosine.
using Smallest = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
}>;


Smallest loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(static_cast<float>(step) * 0.25f).SetCommand(0.25f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
