#include <Utilities/Math/Pid/Controller.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the PID modules, one case each, against the equation of the module. The sampling time is 1 ms (FixedRate(1000)) unless
// the case says otherwise. Equations: Astrom and Hagglund, PID Controllers: Theory, Design and Tuning, 2nd ed., ISA 1995.


namespace {


// P = Kp (b r - y): with b = 1 the proportional term is Kp e; with b = 0 the reference does not act.
void CheckProportional() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(2.0f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.5, 1e-6);
}


void CheckProportionalSetpointWeight() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(2.0f).SetpointWeights(0.0f, 1.0f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -0.5, 1e-6);
}


// I(k) = I(k-1) + Ki e Ts: a constant error e gives I(k) = Ki e k Ts exactly. Here Ki e Ts = 3 * 2 * 0.001, so after 10 steps 0.06.
void CheckIntegralRamp() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(3.0f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 10; ++step) {
		pid.SetReference(2.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(pid.Get(), 0.06, 1e-5);
}


// D = Kd (e(k) - e(k-1)) / Ts: a step of the error of 1 with Kd = 0.5 gives 500 for one step, then 0 while the error stays.
void CheckDerivativeOnError() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Derivative(0.5f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 0.0, 1e-6);

	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 500.0, 1e-2);

	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 0.0, 1e-6);
}


// Derivative on measurement: D = -Kd dy/dt. A feedback rising by 0.001 per step with Kd = 0.5 gives -0.5 per step (after the first).
void CheckDerivativeOnMeasurement() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Derivative(0.5f).DerivativeOnMeasurement().FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 5; ++step) {
		pid.SetReference(0.0f).SetFeedback(0.001f * static_cast<float>(step)).Resolve();
	}
	VHAL_CHECK_NEAR(pid.Get(), -0.5, 1e-4);
}


// Filtered derivative D = N (Kd e - LPF(Kd e)) with the backward-Euler low-pass of time constant 1/N. For a step of the error A at the
// first step, Kd e = x = Kd A is constant, the low-pass output is x (1 - alpha^(k+1)) with alpha = tau / (tau + 1) and tau = 1 / (N Ts),
// so D_k = N x alpha^(k+1). With N = 50 Hz, Ts = 1 ms, Kd = 0.5 and A = 1: N x = 25 and alpha = 20 / 21.
void CheckDerivativeFilterStep() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Derivative(0.5f).DerivativeFilter(50.0f).FixedRate(1000);
	}>;

	PidController pid;
	double alpha = 20.0 / 21.0;
	for (int step = 0; step < 10; ++step) {
		pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
		double expected = 25.0 * std::pow(alpha, step + 1);
		VHAL_CHECK_NEAR(pid.Get(), expected, 1e-3);
	}
}


void CheckOutputLimits() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(10.0f).OutputLimits(-1.0f, 1.0f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	pid.SetReference(-1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -1.0, 1e-6);
}


// The output moves at most R Ts per step toward a target of 5: with R = 100 per second and Ts = 1 ms, the output is 0.1 k after k steps,
// until it reaches the target at step 50.
void CheckOutputRateLimit() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).OutputLimits(-10.0f, 10.0f).OutputRateLimit(100.0f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 1; step <= 60; ++step) {
		pid.SetReference(5.0f).SetFeedback(0.0f).Resolve();
		double expected = std::fmin(0.1 * step, 5.0);
		VHAL_CHECK_NEAR(pid.Get(), expected, 1e-4);
	}
}


// The integrator stops at its limit: with Ki = 1 and a constant error of 1, I = 0.2 after 200 steps and stays there.
void CheckIntegratorLimits() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1.0f).IntegratorLimits(-0.2f, 0.2f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 1000; ++step) {
		pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(pid.Get(), 0.2, 1e-5);
	VHAL_CHECK_NEAR(pid.GetIntegral(), 0.2, 1e-5);
}


// The integrator state read back after a few updates: Ki = 2 at Ts = 1 ms, so each update adds 2 ms e to the integrator. With the errors
// 1, -0.5 and 2 the integrator is 2 ms (1 - 0.5 + 2) = 0.003 after the third update, which the test computes from those errors.
void CheckGetIntegral() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(0.5f).Integral(2.0f).FixedRate(1000);
	}>;

	PidController pid;
	const float errors[3] = { 1.0f, -0.5f, 2.0f };
	double expected = 0.0;
	for (float error : errors) {
		pid.SetReference(error).SetFeedback(0.0f).Resolve();
		expected += 2.0 * 1.0e-3 * static_cast<double>(error);
	}
	VHAL_CHECK_NEAR(pid.GetIntegral(), expected, 1e-6);
	VHAL_CHECK_NEAR(pid.Get(), 0.5 * 2.0 + expected, 1e-5);
}


// Conditional integration: the integrator stops while the output is saturated in the direction of the error. Ki = 1000 and e = 5 give
// an increment of 5 per step; the output saturates at 1 after the first step, the integrator holds at 5. A negative error then gives
// I = 5 - 5 = 0 at once: no windup.
void CheckConditionalIntegration() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1000.0f).OutputLimits(-1.0f, 1.0f).ConditionalIntegration().FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 10; ++step) {
		pid.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	pid.SetReference(-5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 0.0, 1e-5);
}


// Back-calculation: I(k) = I(k-1) + (Ki e + Kb (u_sat - u_unsat)) Ts, with the excess of the step. With Ki = 1000, e = 5, Kb = 50 and
// the limit at 1, u_unsat = I + 5 and a = Kb Ts = 0.05: I(k) = (1 - a) I(k-1) + c (1 - a) + a with c = Ki e Ts = 5, so
// I(k) = I* (1 - (1 - a)^k) with I* = c (1 - a) / a + 1 = 96. After three steps I = 96 (1 - 0.95^3) = 13.692. Widening the limits then
// gives the output I + c = 18.692 at the fourth step, with no excess.
void CheckBackCalculation() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1000.0f).OutputLimits(-1.0f, 1.0f).BackCalculation(50.0f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 3; ++step) {
		pid.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	pid.SetOutputLimits(-1000.0f, 1000.0f);
	pid.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 18.692, 1e-3);
}


// The back-calculation integrator, one and two steps, by hand from the module's formula. Each step adds Ki e Ts = 1000 * 5 * 0.001 = 5
// to the integrator, then adds Kb Ts (sat(u) - u) with u the integrator, Kb Ts = 0.05 and sat the limits [-1, 1]:
// step 1: u = 5, the excess is 1 - 5 = -4, so the integrator is 5 - 0.2 = 4.8, and the output is the limit 1;
// step 2: u = 4.8 + 5 = 9.8, the excess is 1 - 9.8 = -8.8, so the integrator is 9.8 - 0.44 = 9.36, and the output is the limit 1.
// The integrator is read at step 3 with the limits widened and the error zero: the excess is zero, and the output is 9.36.
void CheckBackCalculationOneAndTwoSteps() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1000.0f).OutputLimits(-1.0f, 1.0f).BackCalculation(50.0f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	pid.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	pid.SetOutputLimits(-1000.0f, 1000.0f);
	pid.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 9.36, 1e-4);
}


// The feedforward term is added to the sum: with the error zero the output is the feedforward value.
void CheckFeedforward() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Feedforward().FixedRate(1000);
	}>;

	PidController pid;
	pid.SetFeedforward(0.7f).SetReference(0.5f).SetFeedback(0.5f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 0.7, 1e-6);
}


// The inverted plant: the error is feedback minus reference, so the proportional term is Kp (y - r) = 2 (0.25 - 1) = -1.5.
void CheckInverted() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(2.0f).Inverted().FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -1.5, 1e-6);
}


// Tracking: the output is the tracked value and the integrator follows it, so the output does not step when tracking ends with the error
// zero: it is P + I = 0 + 0.3.
void CheckTracking() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).Integral(1.0f).Tracking().FixedRate(1000);
	}>;

	PidController pid;
	pid.SetTracking(true, 0.3f).SetReference(0.5f).SetFeedback(0.5f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 0.3, 1e-6);

	pid.SetTracking(false, 0.0f).SetReference(0.5f).SetFeedback(0.5f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 0.3, 1e-6);
}


// A frozen controller holds its output while the inputs change, and resumes when it is unfrozen.
void CheckFreezable() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).Freezable().FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	pid.SetFrozen(true).SetReference(2.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	pid.SetFrozen(false).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 2.0, 1e-6);
}


// The last error keeps the sign of the controller: reference minus feedback, here 1 - 0.25.
void CheckTrackError() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).TrackError().FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), 0.75, 1e-6);
}


// A cyclic input over [0, 360): the error of 10 - 350 = -340 wraps to +20, and 350 - 10 = 340 wraps to -20.
void CheckCyclicInput() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).CyclicInput(0.0f, 360.0f).TrackError().FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(10.0f).SetFeedback(350.0f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), 20.0, 1e-4);
	VHAL_CHECK_NEAR(pid.Get(), 20.0, 1e-4);

	pid.SetReference(350.0f).SetFeedback(10.0f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), -20.0, 1e-4);
}


// The back-calculation gain at a fixed rate of 1 kHz: 0 < Kb Ts < 2 means 0 < Kb < 2000. A refused gain returns false and leaves the old
// gain, so the controller runs as the one that never received it: the same outputs step by step.
void CheckBackCalculationSetter() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).Integral(1.0f).OutputLimits(-1.0f, 1.0f).BackCalculation(0.5f).FixedRate(1000);
	}>;

	using Pid1500 = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).Integral(1.0f).OutputLimits(-1.0f, 1.0f).BackCalculation(1500.0f).FixedRate(1000);
	}>;

	PidController refused;
	PidController plain;
	VHAL_CHECK(refused.SetBackCalculation(2000.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetBackCalculation(0.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(refused.SetBackCalculation(-1.0f) == ResultStatus::invalidParameter);

	PidController accepted;
	VHAL_CHECK(accepted.SetBackCalculation(1500.0f) == ResultStatus::ok);
	Pid1500 built1500;

	for (int step = 0; step < 50; ++step) {
		float feedback = step < 25 ? 0.0f : 3.0f;
		refused.SetReference(2.0f).SetFeedback(feedback).Resolve();
		plain.SetReference(2.0f).SetFeedback(feedback).Resolve();
		VHAL_CHECK_NEAR(refused.Get(), plain.Get(), 0.0);

		accepted.SetReference(2.0f).SetFeedback(feedback).Resolve();
		built1500.SetReference(2.0f).SetFeedback(feedback).Resolve();
		VHAL_CHECK_NEAR(accepted.Get(), built1500.Get(), 0.0);
	}
}


// An inverted plant with a dead zone [85, 95] on [0, 360), Kp = 1. The values are worked out from the rules before the run.
// r = 200, y = 50: e = 150 stays, but its path 50 -> 200 crosses the zone, so the error takes the other way, 150 - 360 = -210, and
// inverted it is +210. r = 50, y = 200: e = -150, the path 200 -> 50 crosses the zone, so the error is -150 + 360 = 210 and inverted -210.
// r = 300, y = 20: e = 280 wraps to -80; the path -60 -> 20 does not reach the zone or its copy one cycle lower (-275 to -265), so the
// error stays -80 and inverted it is +80.
void CheckInvertedDeadZone() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).Inverted().CyclicInput(0.0f, 360.0f).DeadZone(85.0f, 95.0f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(200.0f).SetFeedback(50.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 210.0, 1e-4);

	pid.SetReference(50.0f).SetFeedback(200.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -210.0, 1e-4);

	pid.SetReference(300.0f).SetFeedback(20.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 80.0, 1e-4);
}


// The setters that refuse return a status and keep the old value. With iq24 at 1 kHz and N = 50, the derivative filter's gain is
// Kd 50 / 1.05: 2 gives 95.2 and 3 gives 142.9, which is beyond the range (128). A variable rate has a rate-dependent gain: Kd 2.9 gives
// 138 at 1 kHz, beyond the range, and 97 at 100 Hz.
void CheckSetterRefusals() {
	using FilterIq = Pid::Controller<+[] {
		return Pid::Builder<iq24>().Derivative(2.0f).DerivativeFilter(50.0f).FixedRate(1000);
	}>;

	// SetDerivative beyond the range is refused with outOfRange, and the gain of 2 stays: the step response is that of Kd 2.
	FilterIq kept;
	FilterIq reference;
	VHAL_CHECK(kept.SetDerivative(3.0f) == ResultStatus::outOfRange);
	kept.SetReference(iq24::FromFloat(0.1f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	reference.SetReference(iq24::FromFloat(0.1f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	VHAL_CHECK(kept.Get() == reference.Get());

	// SetBackCalculation: a value that does not fit iq24 is outOfRange (500 > 128), before the bound on Kb Ts is looked at.
	using BackIq = Pid::Controller<+[] {
		return Pid::Builder<iq24>().Integral(1.0f).OutputLimits(-1.0f, 1.0f).BackCalculation(0.5f).FixedRate(1000);
	}>;
	BackIq back;
	VHAL_CHECK(back.SetBackCalculation(500.0f) == ResultStatus::outOfRange);
	VHAL_CHECK(back.SetBackCalculation(0.0f) == ResultStatus::invalidParameter);

	// SetSamplingFrequency: a rate at which the coefficient is beyond the range is outOfRange, and the rate stays; a lower one is accepted.
	using RatedIq = Pid::Controller<+[] {
		return Pid::Builder<iq24>().Derivative(2.0f).DerivativeFilter(50.0f).VariableRate();
	}>;
	RatedIq rated;
	VHAL_CHECK(rated.SetDerivative(2.9f) == ResultStatus::ok);
	VHAL_CHECK(rated.SetSamplingFrequency(1000) == ResultStatus::outOfRange);
	VHAL_CHECK(rated.SetSamplingFrequency(100) == ResultStatus::ok);

	// SetSamplingFrequency: a rate at which Kb Ts reaches 2 is invalidParameter (1500 * 0.002 = 3 at 500 Hz).
	using BackRated = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1.0f).OutputLimits(-1.0f, 1.0f).BackCalculation(1500.0f).VariableRate();
	}>;
	BackRated backRated;
	VHAL_CHECK(backRated.SetSamplingFrequency(500) == ResultStatus::invalidParameter);
	VHAL_CHECK(backRated.SetSamplingFrequency(1000) == ResultStatus::ok);
}


// Derivative on measurement with a cyclic input over [0, 360): the measurement moves from 350 to 0, which is +10 degrees. The change of
// -y is 350 and wraps to -10, so D = -Kd dy/dt = -0.5 * 10 / 0.001 = -5000. The unfiltered term gives that at once.
void CheckDerivativeOnMeasurementWraps() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Derivative(0.5f).DerivativeOnMeasurement().CyclicInput(0.0f, 360.0f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 10; ++step) {
		pid.SetReference(0.0f).SetFeedback(350.0f).Resolve();
	}
	pid.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -5000.0, 1e-2);
}


// The same step through the filter with N = 50 1/s: the filter is settled at zero after the steady measurement, so the first step gives
// p/(1+p) times the term, p = N Ts = 0.05: -5000 * 0.05 / 1.05.
void CheckDerivativeOnMeasurementWrapsFiltered() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>()
			.Derivative(0.5f)
			.DerivativeOnMeasurement()
			.DerivativeFilter(50.0f)
			.CyclicInput(0.0f, 360.0f)
			.FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 2000; ++step) {
		pid.SetReference(0.0f).SetFeedback(350.0f).Resolve();
	}
	pid.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -5000.0 * 0.05 / 1.05, 1e-2);
}


// Derivative on the error with a cyclic input: the reference 0 and the feedback 179 give the error -179; the feedback 181 gives -181,
// which wraps to +179. The change 358 wraps to -2, so D = Kd (-2) / Ts = -1000 for Kd = 0.5.
void CheckDerivativeAcrossAntipode() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Derivative(0.5f).CyclicInput(0.0f, 360.0f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 10; ++step) {
		pid.SetReference(0.0f).SetFeedback(179.0f).Resolve();
	}
	pid.SetReference(0.0f).SetFeedback(181.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -1000.0, 1e-2);
}


// The same crossing through the filter, after it has settled: p/(1+p) times -1000 with N = 50 1/s.
void CheckDerivativeAcrossAntipodeFiltered() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Derivative(0.5f).DerivativeFilter(50.0f).CyclicInput(0.0f, 360.0f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 2000; ++step) {
		pid.SetReference(0.0f).SetFeedback(179.0f).Resolve();
	}
	pid.SetReference(0.0f).SetFeedback(181.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), -1000.0 * 0.05 / 1.05, 1e-2);
}


// A dead zone [85, 95] on [0, 360): a reference in the zone moves to the nearer edge, and a tie goes to the start. A reference of 92 is
// moved to 95, and the path 0 -> 95 crosses the zone, so the error goes the other way: 95 - 360 = -265.
void CheckDeadZone() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>()
			.Proportional(1.0f)
			.CyclicInput(0.0f, 360.0f)
			.DeadZone(85.0f, 95.0f)
			.TrackError()
			.FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(90.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), 85.0, 1e-4);

	pid.SetReference(92.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), -265.0, 1e-3);
}


// The clamped dead zone: a reference below the zone is held at its start, one above it at its end, and the error is not wrapped.
void CheckDeadZoneClamped() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>()
			.Proportional(1.0f)
			.CyclicInput(0.0f, 360.0f)
			.DeadZoneClamped(85.0f, 95.0f)
			.TrackError()
			.FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(50.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), 85.0, 1e-4);

	pid.SetReference(200.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), 95.0, 1e-4);

	pid.SetReference(90.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.GetLastError(), 90.0, 1e-4);
}


// Settled: the error inside [-0.1, 0.1] for 5.5 ms fires once; it fires again after the error leaves the band and comes back.
using SettledPid = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Settled(-0.1f, 0.1f, 0.0055f).FixedRate(1000);
}>;

int settledCalls = 0;


void OnSettled(SettledPid& self) {
	(void)self;
	settledCalls++;
}


void CheckSettled() {
	settledCalls = 0;
	SettledPid pid;
	pid.SetSettledHandler(SettledPid::Handler::Bind<&OnSettled>());

	for (int step = 0; step < 10; ++step) {
		pid.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(settledCalls, 1);

	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	for (int step = 0; step < 10; ++step) {
		pid.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(settledCalls, 2);
}


// Unsettled: the error outside [-0.5, 0.5] for 2.5 ms fires once, and again after a return inside the band.
using UnsettledPid = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(1.0f).Unsettled(-0.5f, 0.5f, 0.0025f).FixedRate(1000);
}>;

int unsettledCalls = 0;


void OnUnsettled(UnsettledPid& self) {
	(void)self;
	unsettledCalls++;
}


void CheckUnsettled() {
	unsettledCalls = 0;
	UnsettledPid pid;
	pid.SetUnsettledHandler(UnsettledPid::Handler::Bind<&OnUnsettled>());

	for (int step = 0; step < 5; ++step) {
		pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(unsettledCalls, 1);

	pid.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	for (int step = 0; step < 5; ++step) {
		pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(unsettledCalls, 2);
}


// A hold of 0.2 s at 1 kHz is 200 samples, more than the range of iq24 (128). The settled and the unsettled event of the float and the
// iq24 controllers fire at the same step: the 200th step of the hold, index 199.
template<typename Num>
struct HoldRecord {
	static inline int step = 0;
	static inline int settledStep = -1;
	static inline int unsettledStep = -1;
};


template<typename Num>
using HoldPid = Pid::Controller<+[] {
	return Pid::Builder<Num>().Proportional(1.0f).Settled(-0.1f, 0.1f, 0.2f).Unsettled(-0.5f, 0.5f, 0.2f).FixedRate(1000);
}>;


template<typename Num>
void OnHoldSettled(HoldPid<Num>& self) {
	(void)self;
	if (HoldRecord<Num>::settledStep < 0) {
		HoldRecord<Num>::settledStep = HoldRecord<Num>::step;
	}
}


template<typename Num>
void OnHoldUnsettled(HoldPid<Num>& self) {
	(void)self;
	if (HoldRecord<Num>::unsettledStep < 0) {
		HoldRecord<Num>::unsettledStep = HoldRecord<Num>::step;
	}
}


// The step at which the settled event fires with the error held at zero.
template<typename Num>
int SettledStepOf() {
	HoldRecord<Num>::step = 0;
	HoldRecord<Num>::settledStep = -1;
	HoldPid<Num> pid;
	pid.SetSettledHandler(HoldPid<Num>::Handler::template Bind<&OnHoldSettled<Num>>());
	for (int step = 0; step < 300; ++step) {
		HoldRecord<Num>::step = step;
		pid.SetReference(Num(0.0f)).SetFeedback(Num(0.0f)).Resolve();
	}
	return HoldRecord<Num>::settledStep;
}


// The step at which the unsettled event fires with the error held at one, outside the band [-0.5, 0.5].
template<typename Num>
int UnsettledStepOf() {
	HoldRecord<Num>::step = 0;
	HoldRecord<Num>::unsettledStep = -1;
	HoldPid<Num> pid;
	pid.SetUnsettledHandler(HoldPid<Num>::Handler::template Bind<&OnHoldUnsettled<Num>>());
	for (int step = 0; step < 300; ++step) {
		HoldRecord<Num>::step = step;
		pid.SetReference(Num(1.0f)).SetFeedback(Num(0.0f)).Resolve();
	}
	return HoldRecord<Num>::unsettledStep;
}


void CheckHoldAcrossNumberTypes() {
	VHAL_CHECK_EQ(SettledStepOf<float>(), 199);
	VHAL_CHECK_EQ(SettledStepOf<iq24>(), 199);
	VHAL_CHECK_EQ(UnsettledStepOf<float>(), 199);
	VHAL_CHECK_EQ(UnsettledStepOf<iq24>(), 199);
}


// The gains of the schedule at the schedule value: P = 2 at 50 (the midpoint of 1 at 0 and 3 at 100), and the end gains outside the table.
void CheckGainSchedule() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>()
			.GainSchedule(Pid::Table<float, 2>{{
				{0.0f, 1.0f, 0.0f, 0.0f},
				{100.0f, 3.0f, 0.0f, 0.0f}
			}})
			.FixedRate(1000);
	}>;

	PidController pid;
	VHAL_CHECK(pid.SetScheduleValue(50.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 2.0, 1e-6);

	VHAL_CHECK(pid.SetScheduleValue(-10.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-6);

	VHAL_CHECK(pid.SetScheduleValue(200.0f) == ResultStatus::ok);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 3.0, 1e-6);
}


// The variable rate: a sampling frequency of 500 Hz doubles the integrator step of 1000 Hz. A rate of zero is refused.
void CheckVariableRate() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1.0f).VariableRate();
	}>;

	PidController pid;
	pid.SetSamplingFrequency(500);
	for (int step = 0; step < 10; ++step) {
		pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(pid.Get(), 0.02, 1e-5);

	// A rate of zero is refused and the rate stays at 500 Hz: the next step adds 0.002.
	VHAL_CHECK(pid.SetSamplingFrequency(0) == ResultStatus::invalidParameter);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 0.022, 1e-5);
}


// The velocity form equals the position form when both start from zero error history: u(k) = u(k-1) + Kp (e - e1) + Ki Ts e is the sum
// of the position terms, so the two outputs agree at every step (no saturation, no derivative here).
void CheckVelocityMatchesPosition() {
	using Position = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(2.0f).Integral(3.0f).FixedRate(1000);
	}>;
	using Velocity = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(2.0f).Integral(3.0f).Velocity().FixedRate(1000);
	}>;

	Position position;
	Velocity velocity;
	for (int step = 0; step < 50; ++step) {
		float error = 0.1f * static_cast<float>((step * 7) % 5) - 0.2f;
		position.SetReference(error).SetFeedback(0.0f).Resolve();
		velocity.SetReference(error).SetFeedback(0.0f).Resolve();
		VHAL_CHECK_NEAR(velocity.Get(), position.Get(), 1e-5);
	}
}


}


int main() {
	CheckProportional();
	CheckProportionalSetpointWeight();
	CheckIntegralRamp();
	CheckDerivativeOnError();
	CheckDerivativeOnMeasurement();
	CheckDerivativeFilterStep();
	CheckOutputLimits();
	CheckOutputRateLimit();
	CheckIntegratorLimits();
	CheckGetIntegral();
	CheckConditionalIntegration();
	CheckBackCalculation();
	CheckBackCalculationOneAndTwoSteps();
	CheckFeedforward();
	CheckInverted();
	CheckTracking();
	CheckFreezable();
	CheckTrackError();
	CheckCyclicInput();
	CheckBackCalculationSetter();
	CheckInvertedDeadZone();
	CheckSetterRefusals();
	CheckDerivativeOnMeasurementWraps();
	CheckDerivativeOnMeasurementWrapsFiltered();
	CheckDerivativeAcrossAntipode();
	CheckDerivativeAcrossAntipodeFiltered();
	CheckDeadZone();
	CheckDeadZoneClamped();
	CheckSettled();
	CheckUnsettled();
	CheckHoldAcrossNumberTypes();
	CheckGainSchedule();
	CheckVariableRate();
	CheckVelocityMatchesPosition();
	return VhalCheck::Finish("TestPidModules");
}
