// expect: PID: GainSchedule replaces Integral: remove the Integral call
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.GainSchedule(Pid::Table<float, 1>{{
			{0.0f, 1.0f, 0.0f, 0.0f}
		}})
		.Integral(1.0f)
		.FixedRate(1000);
}>;

Bad bad;
