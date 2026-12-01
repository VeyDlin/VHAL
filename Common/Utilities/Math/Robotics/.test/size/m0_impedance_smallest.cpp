// Smallest impedance, Cortex-M0+ (no FPU, the float forms in software): one axis with the three desired values; one force of a position and velocity.
#include <Utilities/Math/Robotics/Control/Impedance.h>


using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Axis()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f);
}>;


float SizeRun(float target, float dt) {
	Compliance control;
	control.SetStiffness(target);
	return control.Force(target, dt, 0.0f, target, dt);
}
