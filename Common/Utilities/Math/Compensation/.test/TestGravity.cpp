#include <Utilities/Math/Compensation/Gravity/Gravity.h>
#include <Utilities/Math/Models/Constants.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <concepts>
#include <limits>


// Host tests of the single-link gravity compensation: the torque m g l cos(2 pi theta) at an angle theta in turns from the horizontal,
// the offset, and the periodicity of the angle. The expected values are written from the same equation, with g = 9.80665 m/s^2: the
// standard acceleration due to gravity of the 3rd CGPM (1901), declaration 2, item 3, 980.665 cm/s^2 (BIPM).


namespace {


template<std::floating_point T>
bool Near(T value, T expected) {
	return std::fabs(value - expected) < static_cast<T>(1.0e-5);
}


// m g l for the first link: 0.5 kg, 0.1 m, so 0.5 * 9.80665 * 0.1 = 0.4903325 N m.
using Link = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.5f, 0.1f);
}>;

using LinkOffset = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.5f, 0.1f).Offset(0.2f);
}>;

// m g l for the double link: 2 kg, 0.25 m, so 2 * 9.80665 * 0.25 = 4.903325 N m.
using LinkDouble = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<double>().Link(2.0, 0.25);
}>;


}


int main() {
	Link link;

	// Horizontal (theta = 0): the full moment m g l. A plain sine would give zero here.
	VHAL_CHECK(Near<float>(link.Torque(0.0f), 0.4903325f));

	// Vertical arm (theta = 1/4 turn, 90 degrees): no moment.
	VHAL_CHECK(Near<float>(link.Torque(0.25f), 0.0f));

	// Arm pointing down-horizontal opposite (theta = 1/2 turn, 180 degrees): the moment reverses.
	VHAL_CHECK(Near<float>(link.Torque(0.5f), -0.4903325f));

	// 60 degrees: cos 60 = 0.5, so the moment is half of m g l. The angle is in turns, so 1/6 turn is 60 degrees.
	VHAL_CHECK(Near<float>(link.Torque(1.0f / 6.0f), 0.24516625f));

	// The angle is periodic: one full turn gives the torque of zero turns.
	VHAL_CHECK(Near<float>(link.Torque(1.0f), 0.4903325f));

	// The offset is a constant added to the torque of the link, and it is present only in the configuration that has it.
	LinkOffset withOffset;
	VHAL_CHECK(Near<float>(withOffset.Torque(0.0f), 0.6903325f));
	VHAL_CHECK(Near<float>(withOffset.Torque(0.5f), -0.2903325f));

	// The double form: 2 kg at 0.25 m, at 120 degrees (1/3 turn) cos is -0.5.
	LinkDouble doubleLink;
	VHAL_CHECK(Near<double>(doubleLink.Torque(0.0), 4.903325));
	VHAL_CHECK(Near<double>(doubleLink.Torque(1.0 / 3.0), -2.4516625));

	// The offset is set at run time. A value that fits is kept. A NaN is invalidParameter and an infinite value is outOfRange, and each
	// keeps the old offset.
	{
		LinkOffset counterweight;

		VHAL_CHECK(counterweight.SetOffset(0.5f) == ResultStatus::ok);
		VHAL_CHECK(Near<float>(counterweight.Torque(0.0f), 0.9903325f));
		VHAL_CHECK(counterweight.SetOffset(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter);
		VHAL_CHECK(counterweight.SetOffset(std::numeric_limits<float>::infinity()) == ResultStatus::outOfRange);
		VHAL_CHECK(Near<float>(counterweight.Torque(0.0f), 0.9903325f));
	}

	// The standard gravity is one shared constant: 9.80665 m/s^2 in both precisions, and the simulation's name for it is the same value,
	// so the compensation and the simulation cannot drift apart. The float literal is the nearest float to the double value.
	{
		VHAL_CHECK(Models::StandardGravity<double>() == 9.80665);
		VHAL_CHECK(Models::StandardGravity<float>() == 9.80665f);
		VHAL_CHECK(Simulation::StandardGravity<double>() == Models::StandardGravity<double>());
		VHAL_CHECK(Simulation::StandardGravity<float>() == Models::StandardGravity<float>());
	}

	return VhalCheck::Finish("TestGravity");
}
