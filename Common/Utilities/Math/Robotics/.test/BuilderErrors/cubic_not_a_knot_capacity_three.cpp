// expect: Cubic: NotAKnot needs a capacity of four knots
#include <Utilities/Math/Robotics/Spline/Cubic.h>

using Spline = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().NotAKnot();
}, 3>;

static_assert(sizeof(Spline) > 0);
