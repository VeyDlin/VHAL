#include <VHAL.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>
#include <Utilities/Math/Tuning/Gains.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the application of a rule's gains to a PID::Controller through its refusing setters. The controller is a float PID with
// a proportional, an integral and a derivative gain, at a rate of 1000 Hz, with no output limits. With a reference of 3 and a feedback of
// zero, the first output of the controller is Kp 3, plus the integral Ki 3 Ts, plus the derivative Kd 3 / Ts from the first step, which
// the test avoids by giving the derivative a zero gain before the run of the gain check.
//
// The gains are in the parallel form that PID::Controller stores. A value the float controller cannot hold is refused with outOfRange, and
// the controller keeps all of its gains, not only the refused one (R1).
//
// Bounds, derived before the run. The output after one step is Kp 3 exactly in float, since Kp is 1 or 2 and the integral and the
// derivative are zero. The bound is 1e-6.


namespace {


using Tuned = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.Derivative(0.0f)
		.FixedRate(1000);
}>;


// The first output for a reference of three and a feedback of zero.
float FirstOutput(Tuned& tuned) {
	tuned.SetReference(3.0f).SetFeedback(0.0f).Resolve();
	return tuned.Get();
}


// A rule's gains that all pass: Kp 2, Ki 0, Kd 0. The controller then gives 6 at the first step.
void CheckApplied() {
	Tuned tuned;
	Tuning::Gains<double> gains;
	gains.proportional = 2.0;
	VHAL_CHECK(Tuning::ApplyGains(tuned, gains) == ResultStatus::ok);
	VHAL_CHECK_NEAR(FirstOutput(tuned), 6.0, 1e-6);
}


// The integral gain of a rule is stored in the controller: Ki 1000 gives an integral of 1000 Ts e = 3 at the first step, so the output
// is Kp 3 + 3 = 6 with Kp 1. The gain is a parallel form Ki = Kp / Ti, so the output includes it.
void CheckAppliedIntegral() {
	Tuned tuned;
	Tuning::Gains<double> gains;
	gains.proportional = 1.0;
	gains.integral = 1000.0;
	VHAL_CHECK(Tuning::ApplyGains(tuned, gains) == ResultStatus::ok);
	VHAL_CHECK_NEAR(FirstOutput(tuned), 6.0, 1e-5);
}


// The second gain of the set is out of range for float (1e300 does not fit), so the whole set is refused, and the proportional gain that
// passed its own check stays at 1. Before the refusal the output is 3, so a partial application would give 6 and fail the check.
void CheckRefusedKeepsAllGains() {
	Tuned tuned;
	Tuning::Gains<double> gains;
	gains.proportional = 2.0;
	gains.derivative = 1e300;
	VHAL_CHECK(Tuning::ApplyGains(tuned, gains) == ResultStatus::outOfRange);
	VHAL_CHECK_NEAR(FirstOutput(tuned), 3.0, 1e-6);
}


}


int main() {
	CheckApplied();
	CheckAppliedIntegral();
	CheckRefusedKeepsAllGains();
	return VhalCheck::Finish("TestApplyGains");
}
