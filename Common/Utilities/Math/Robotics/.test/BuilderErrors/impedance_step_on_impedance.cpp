// expect: Step is the admittance
#include <Utilities/Math/Robotics/Control/Impedance.h>

using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>().Impedance().Axis().Mass(2.0f).Damping(40.0f).Stiffness(400.0f);
}>;

void Use() {
	Compliance control;
	control.Step(0.0f);
}
