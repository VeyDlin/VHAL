#include <Utilities/Math/FOC/Loop.h>


// The smallest float loop with the FastTrig option, and the space vector modulator in place of the sine PWM.
using Modulated = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).FastTrig().VoltageMode().SpaceVector();
}>;


Modulated loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(static_cast<float>(step) * 0.001f).SetCommand(0.25f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
