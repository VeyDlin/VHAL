// Admittance, Cortex-M0+ (no FPU, the float forms in software): one axis, the exact update at 1 ms, one step with a run-time stiffness change.
#include <Utilities/Math/Robotics/Control/Impedance.h>


using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Admittance()
		.Axis()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f)
		.Period(0.001f);
}>;


float SizeRun(float target, float dt) {
	Compliance control;
	control.SetStiffness(target);
	return control.Step(dt);
}
