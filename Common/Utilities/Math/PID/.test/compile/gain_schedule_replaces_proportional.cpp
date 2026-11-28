// expect: PID: GainSchedule replaces Proportional: remove the Proportional call
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.GainSchedule(PID::Table<float, 1>{{
			{0.0f, 1.0f, 0.0f, 0.0f}
		}})
		.FixedRate(1000);
}>;

Bad bad;
