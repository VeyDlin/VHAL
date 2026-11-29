// expect: FOC: the loop needs one modulator
#include <Utilities/Math/FOC/Loop.h>


using NoModulator = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode();
}>;

NoModulator loop;
