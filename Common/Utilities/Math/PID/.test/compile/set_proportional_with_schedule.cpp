// expect: constraints not satisfied
#include <Utilities/Math/PID/Controller.h>

using Scheduled = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.GainSchedule(PID::Table<float, 1>{{
			{0.0f, 1.0f, 0.0f, 0.0f}
		}})
		.FixedRate(1000);
}>;

void Use(Scheduled& scheduled) {
	scheduled.SetProportional(2.0f);
}
