// expect: PID: choose one dead zone form
#include <Utilities/Math/Pid/Controller.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.DeadZoneClamped(120.0f, 130.0f)
		.FixedRate(1000);
}>;

Bad bad;
