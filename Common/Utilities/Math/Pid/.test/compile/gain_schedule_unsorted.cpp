// expect: PID: GainSchedule rows must rise in their first column
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.GainSchedule(Pid::Table<float, 2>{{
			{100.0f, 3.0f, 0.0f, 0.0f},
			{0.0f, 1.0f, 0.0f, 0.0f}
		}})
		.FixedRate(1000);
}>;

Bad bad;
