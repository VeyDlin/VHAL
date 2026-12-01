// expect: Impedance: Axis or Cartesian is required
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>().Impedance().Mass(2.0f).Damping(40.0f).Stiffness(400.0f);
}>;

static_assert(sizeof(Compliance) > 0);
