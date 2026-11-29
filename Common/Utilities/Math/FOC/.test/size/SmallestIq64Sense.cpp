#include <Utilities/Math/FOC/Loop.h>


// The smallest loop in IQ<24> with a sine table of 64 entries, and the two-shunt current sensing.
using Sensed = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).VoltageMode().SinePwm().CurrentSense();
}>;


Sensed loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22)).SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21))).Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
