// expect: Impedance: the damping must not be negative
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>().Impedance().Axis().Mass(2.0f).Damping(-1.0f).Stiffness(400.0f);
}>;

static_assert(sizeof(Compliance) > 0);
