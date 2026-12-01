// expect: Impedance: the plant mass must be positive
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>().Impedance().Axis().Mass(2.0f).Damping(40.0f).Stiffness(400.0f).InertiaShaping(0.0f);
}>;

static_assert(sizeof(Compliance) > 0);
