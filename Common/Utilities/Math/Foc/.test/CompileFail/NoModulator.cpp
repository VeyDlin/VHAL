// expect: FOC: the loop needs one modulator
#include <Utilities/Math/Foc/Loop.h>


using NoModulator = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode();
}>;

NoModulator loop;
