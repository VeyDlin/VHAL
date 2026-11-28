// expect: Plan
#include <Utilities/Math/Motion/OnlineTrajectory.h>


// The online trajectory has no plan of its own: a new target is SetTarget at any tick.
using Move = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f).Retarget();
}>;


void Use() {
	Move move;
	move.Plan(0.0f, 1.0f);
}
