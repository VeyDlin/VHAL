// expect: PID: the fixed rate of the outer level times Ratio is the tick of the inner levels
#include <Utilities/Math/PID/Cascade.h>

using Outer = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(100);
}>;

using Inner = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(1000);
}>;

using Bad = PID::Cascade<Outer, Inner, 4>;

Bad bad;
