// expect: GainSetters
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>


// A PI controller has no derivative setter, so a rule's three gains cannot all be applied to it, and the call is refused at compile time
// rather than skipping the derivative.
using Pi = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.FixedRate(1000);
}>;

void Rejected(Pi& pi, const Tuning::Gains<float>& gains) {
	static_cast<void>(Tuning::ApplyGains(pi, gains));
}
