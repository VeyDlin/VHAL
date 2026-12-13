// expect: constraints not satisfied
#include <Utilities/Math/Pid/Controller.h>

using Scheduled = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.GainSchedule(Pid::Table<float, 1>{{
			{0.0f, 1.0f, 0.0f, 0.0f}
		}})
		.FixedRate(1000);
}>;

void Use(Scheduled& scheduled) {
	scheduled.SetProportional(2.0f);
}
