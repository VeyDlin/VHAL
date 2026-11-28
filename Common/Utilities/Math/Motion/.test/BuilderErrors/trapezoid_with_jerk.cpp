// expect: use SCurveProfile
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


// A jerk limit makes the profile an S-curve: the trapezoid refuses the configuration and names the class to use.
using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;


Move move;
