// expect: Impedance: Force is the impedance law
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>().Admittance().Axis().Mass(2.0f).Damping(40.0f).Stiffness(400.0f).Period(0.001f);
}>;

void Use() {
	Compliance control;
	control.Force(0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
}
