#include <VHAL.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>
#include <Utilities/Math/Tuning/Gains.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the application of a rule's gains to a PID::Controller through its refusing setters. The controllers are float PID
// controllers at a rate of 1000 Hz, with no output limits. With a reference of 3 and a feedback of zero, the first output of a controller
// is Kp 3, plus the integral Ki 3 Ts, plus the derivative Kd 3 / Ts from the first step. A test that sets no integral or derivative gain
// has the output Kp 3 alone.
//
// The gains are in the parallel form that PID::Controller stores. The form of the gains is part of their type (Gains<RealType, Form>):
// a PI rule's gains are applied to a PI or a PID controller, and the PID controller's derivative gain is set to zero through its setter.
// A value the float controller cannot hold is refused with outOfRange, and the controller keeps all of its gains, not only the refused
// one (R1).
//
// Bounds, derived before the run. The output after one step is Kp 3 exactly in float when the integral and derivative are zero. With Ki
// 1000 the integral is 1000 Ts e = 3 at the first step, so the output is 6 with Kp 1, and the bound is 1e-5. With Kd 5 and no zeroing the
// derivative is Kd 3 / Ts = 15000 at the first step, so a derivative that is not zeroed fails the bound of 6 by far. The bound is 1e-6
// where the output is exact.


namespace {


// A PID controller with the three modules, and all three gains zero.
using Tuned = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.Derivative(0.0f)
		.FixedRate(1000);
}>;


// A PI controller: the proportional and the integral module, and no derivative module.
using PiZero = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.FixedRate(1000);
}>;


// A PI controller with an integral gain of 5, which a P rule must zero.
using PiIntegral = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(5.0f)
		.FixedRate(1000);
}>;


// A PID controller with a derivative gain of 5, which a PI rule must zero.
using PidDerivative = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.Derivative(5.0f)
		.FixedRate(1000);
}>;


// The first output for a reference of three and a feedback of zero.
template<typename Controller>
float FirstOutput(Controller& controller) {
	controller.SetReference(3.0f).SetFeedback(0.0f).Resolve();
	return controller.Get();
}


// A PID rule's gains that all pass: Kp 2, Ki 0, Kd 0. The controller then gives 6 at the first step.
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


// A PI rule's gains on a PI controller: Kp 1 and Ki 1000 are set, and the output is 6 as for the PID controller.
void CheckPiOnPi() {
	PiZero pi;
	Tuning::Gains<double, Tuning::Form::PI> gains;
	gains.proportional = 1.0;
	gains.integral = 1000.0;
	VHAL_CHECK(Tuning::ApplyGains(pi, gains) == ResultStatus::ok);
	VHAL_CHECK_NEAR(FirstOutput(pi), 6.0f, 1e-5f);
}


// A PI rule's gains on a PID controller: the derivative module is not used by the form, so its gain is set to zero through its setter.
// The controller had Kd 5, which would give an output of about 15006 at the first step, and the output is 6 once the gain is zeroed.
void CheckPiOnPidZeroesDerivative() {
	PidDerivative pid;
	Tuning::Gains<double, Tuning::Form::PI> gains;
	gains.proportional = 2.0;
	VHAL_CHECK(Tuning::ApplyGains(pid, gains) == ResultStatus::ok);
	VHAL_CHECK_NEAR(FirstOutput(pid), 6.0f, 1e-6f);
}


// A P rule's gains on a PI controller: the integral module is not used by the form, so its gain is zeroed, even though the rule's
// integral field holds 1000. The controller had Ki 5 and would add an integral to the output, so the output is Kp 2 * 3 = 6 once it is
// zeroed.
void CheckPOnPiZeroesIntegral() {
	PiIntegral pi;
	Tuning::Gains<double, Tuning::Form::P> gains;
	gains.proportional = 2.0;
	gains.integral = 1000.0;
	VHAL_CHECK(Tuning::ApplyGains(pi, gains) == ResultStatus::ok);
	VHAL_CHECK_NEAR(FirstOutput(pi), 6.0f, 1e-6f);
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


// The same refusal on a PI controller: the integral value 1e300 does not fit, so the proportional gain 2 is not set and the output stays 3.
void CheckRefusedKeepsAllGainsPi() {
	PiZero pi;
	Tuning::Gains<double, Tuning::Form::PI> gains;
	gains.proportional = 2.0;
	gains.integral = 1e300;
	VHAL_CHECK(Tuning::ApplyGains(pi, gains) == ResultStatus::outOfRange);
	VHAL_CHECK_NEAR(FirstOutput(pi), 3.0f, 1e-6f);
}


}


int main() {
	CheckApplied();
	CheckAppliedIntegral();
	CheckPiOnPi();
	CheckPiOnPidZeroesDerivative();
	CheckPOnPiZeroesIntegral();
	CheckRefusedKeepsAllGains();
	CheckRefusedKeepsAllGainsPi();
	return VhalCheck::Finish("TestApplyGains");
}
