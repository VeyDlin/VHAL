// expect: PID: choose one dead zone form
#include <Utilities/Math/PID/Controller.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.DeadZoneClamped(120.0f, 130.0f)
		.FixedRate(1000);
}>;

Bad bad;
