// expect: PID: GainSchedule replaces Integral: remove the Integral call
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>()
		.GainSchedule(PID::Table<float, 1>{{
			{0.0f, 1.0f, 0.0f, 0.0f}
		}})
		.Integral(1.0f)
		.FixedRate(1000);
}>;

Bad bad;
