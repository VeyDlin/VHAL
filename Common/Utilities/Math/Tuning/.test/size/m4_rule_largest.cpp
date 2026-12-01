// The tuning rules, the largest configuration (Ziegler-Nichols PID, Tyreus-Luyben PID and SIMC PI in one image), Cortex-M4 with the
// single-precision FPU.
#include <Utilities/Math/Tuning/Rule.h>
#include <Utilities/Math/Tuning/Model/Fopdt.h>


float SizeRun(float target, float dt) {
	Tuning::Fopdt<float> model(1.5f, 20.0f, 2.0f);
	Tuning::Gains<float> ziegler = Tuning::Rule::ZieglerNichols<float, Tuning::Form::PID>(target, dt);
	Tuning::Gains<float> tyreus = Tuning::Rule::TyreusLuyben<float, Tuning::Form::PID>(target, dt);
	Tuning::Gains<float, Tuning::Form::PI> simc = Tuning::Rule::Simc<float, Tuning::Form::PI>(model, target);
	return ziegler.proportional + ziegler.integral + ziegler.derivative + tyreus.proportional + tyreus.integral + tyreus.derivative
		+ simc.proportional + simc.integral;
}
