#include <Utilities/Math/FOC/Loop.h>


// The smallest loop in IQ<24> with a sine table of 64 entries, and the bus voltage compensation at 24 V.
using Compensated = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(24.0f);
}>;


Compensated loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22)).SetCommand(IQ<24, 64>::FromRaw(1 << 22)).Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
