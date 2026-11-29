#include <Utilities/Math/FOC/Loop.h>


// An alignment of 100 ticks on an absolute sensor in IQ<24> with a sine table of 64 entries.
using Aligned = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).Alignment(100).VoltageMode().SinePwm();
}>;


Aligned loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22)).SetCommand(IQ<24, 64>::FromRaw(1 << 22)).Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
