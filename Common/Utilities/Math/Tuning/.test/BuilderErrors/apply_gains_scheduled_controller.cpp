// expect: ApplyGains: the controller has no constant proportional gain: a gain-scheduled controller is refused, and so is a controller without the proportional module
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>


// A gain-scheduled controller takes its gains from the table at the schedule value, so a rule's constant gains are not set on it. The
// call is refused at compile time.
using Scheduled = PID::Controller<+[] {
	return PID::Builder<float>()
		.GainSchedule(PID::Table<float, 2>{{
			{0.0f, 2.0f, 1.0f, 0.05f},
			{100.0f, 2.0f, 1.0f, 0.05f}
		}})
		.FixedRate(1000);
}>;

void Rejected(Scheduled& scheduled, const Tuning::Gains<float>& gains) {
	static_cast<void>(Tuning::ApplyGains(scheduled, gains));
}
