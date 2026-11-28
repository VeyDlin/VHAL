// expect: SetJerkLimit
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


// A trapezoid has no jerk limit, so it has no setter for one.
using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


void Use() {
	Move move;
	move.SetJerkLimit(20.0f);
}
