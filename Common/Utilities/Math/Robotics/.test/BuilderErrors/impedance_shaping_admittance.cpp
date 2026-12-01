// expect: Impedance: InertiaShaping needs Impedance
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>().Admittance().Axis().Mass(2.0f).Damping(40.0f).Stiffness(400.0f).Period(0.001f).InertiaShaping(3.0f);
}>;

static_assert(sizeof(Compliance) > 0);
