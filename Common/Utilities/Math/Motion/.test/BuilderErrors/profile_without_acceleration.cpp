// expect: the acceleration limit is not set
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


// A velocity alone is not a profile: the acceleration limit is required.
using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f);
}>;


Move move;
