#include <Utilities/Math/FOC/Loop.h>


// A resolver loop in IQ<24> with a sine table of 64 entries: the resolver angle, the voltage path and the sine modulator.
using Typical = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().ResolverAngle(4, 4096).VoltageMode().SinePwm();
}>;


Typical loop;


int SizeRun(int step) {
	loop.SetRaw(step * 1024).SetCommand(IQ<24, 64>::FromRaw(1 << 22)).Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
