// expect: FOC: SpaceVector is given twice
#include <Utilities/Math/Foc/Loop.h>


using DoubleSpaceVector = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SpaceVector().SpaceVector();
}>;

DoubleSpaceVector loop;
