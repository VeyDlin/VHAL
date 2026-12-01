// expect: ApplyGains: a PID rule needs the derivative module of the controller: a PI controller takes the PI rules
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>


// A PI controller has no derivative module, so the gains of a PID rule cannot all be applied to it. The call is refused at compile time
// rather than skipping the derivative. A PI rule's gains are applied to this controller.
using Pi = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.FixedRate(1000);
}>;

void Rejected(Pi& pi, const Tuning::Gains<float>& gains) {
	static_cast<void>(Tuning::ApplyGains(pi, gains));
}
