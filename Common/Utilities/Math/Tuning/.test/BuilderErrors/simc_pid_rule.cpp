// expect: SIMC here is the PI rule: the PID rule needs a second-order model
#include <Utilities/Math/Tuning/Model/Fopdt.h>
#include <Utilities/Math/Tuning/Rule.h>


// The SIMC rule of this module is the PI form, so a PID request needs a second-order model and is refused.
void Request() {
	const Tuning::Fopdt<float> model(1.0f, 1.0f, 0.0f);
	Tuning::Gains<float> gains = Tuning::Rule::Simc<float, Tuning::Form::PID>(model, 1.0f);
	static_cast<void>(gains);
}
