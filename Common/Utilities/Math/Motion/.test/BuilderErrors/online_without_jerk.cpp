// expect: the jerk limit is not set
#include <Utilities/Math/Motion/OnlineTrajectory.h>


// The online trajectory is third order: its jerk limit is required.
using Move = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Retarget();
}>;


Move move;
