// expect: the jerk limit is not set
#include <Utilities/Math/Motion/SCurveProfile.h>


// The S-curve needs its jerk limit; without Jerk it is the trapezoid, which Profile selects.
using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


Move move;
