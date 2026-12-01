// Largest impedance, Cortex-M0+ (no FPU, the float forms in software): one axis with the force limit and the inertia shaping, one shaped force.
#include <Utilities/Math/Robotics/Control/Impedance.h>


using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Axis()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f)
		.Saturation(30.0f)
		.InertiaShaping(3.0f);
}>;


float SizeRun(float target, float dt) {
	Compliance control;
	control.SetStiffness(target);
	control.SetSaturation(dt);
	return control.ForceShaped(target, dt, 0.0f, target, dt, 0.0f);
}
