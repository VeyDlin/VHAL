// expect: PID: GainSchedule replaces Proportional: remove the Proportional call
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.Proportional(1.0f)
		.GainSchedule(Pid::Table<float, 1>{{
			{0.0f, 1.0f, 0.0f, 0.0f}
		}})
		.FixedRate(1000);
}>;

Bad bad;
