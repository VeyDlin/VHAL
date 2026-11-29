// expect: FOC: SpaceVector is given twice
#include <Utilities/Math/FOC/Loop.h>


using DoubleSpaceVector = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SpaceVector().SpaceVector();
}>;

DoubleSpaceVector loop;
