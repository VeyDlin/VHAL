// expect: Cubic: the capacity is at least two knots
#include <Utilities/Math/Robotics/Spline/Cubic.h>

using Spline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().Natural();
}, 1>;

static_assert(sizeof(Spline) > 0);
