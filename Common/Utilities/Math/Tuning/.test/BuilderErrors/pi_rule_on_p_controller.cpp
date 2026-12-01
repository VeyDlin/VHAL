// expect: ApplyGains: a PI or PID rule needs the integral module of the controller
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>


// A proportional-only controller has no integral module, so the gains of a PI rule cannot be applied to it: the integral would be
// skipped. The call is refused at compile time.
using P = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(1000);
}>;

void Rejected(P& controller, const Tuning::Gains<float, Tuning::Form::PI>& gains) {
	static_cast<void>(Tuning::ApplyGains(controller, gains));
}
