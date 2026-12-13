// expect: PID: the fixed rate of the outer level times Ratio is the tick of the inner levels
#include <Utilities/Math/Pid/Cascade.h>

using Outer = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(100);
}>;

using Inner = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).FixedRate(1000);
}>;

using Bad = Pid::Cascade<Outer, Inner, 4>;

Bad bad;
