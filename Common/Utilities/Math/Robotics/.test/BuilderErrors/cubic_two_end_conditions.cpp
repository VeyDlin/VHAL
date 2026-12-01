// expect: Cubic: one end condition
#include <Utilities/Math/Robotics/Spline/Cubic.h>

using Spline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().Natural().NotAKnot();
}, 8>;

static_assert(sizeof(Spline) > 0);
