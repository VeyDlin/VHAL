#include <Utilities/Math/PID/Controller.h>
#include "PidGolden.h"
#include <VhalCheck.h>
#include <cmath>
#include <cstdio>


// The PID::Controller configurations reproduce the golden sequences of PidGolden.h within the tolerances below. The sampling time is 1 ms
// in every case. Each check names the configuration it builds; the golden sequences are the outputs of the run-time-flag PidController
// at commit b802f89 with the settings of PidGolden.h (regenerated from that commit, see PidGolden.h).
//
// Tolerance of the cases without a derivative filter: 1e-4 absolute. Outputs and errors are within 180 in magnitude, where a float ulp
// is 1.5e-5. The new arithmetic differs from PidController in rounding only (the sampling time multiplies where PidController divided by
// the frequency), and the integrator, the only accumulator, takes at most 240 such roundings.
//
// Tolerance of the velocity case: 3e-3 absolute. The velocity form adds 240 increments to its output, and the output is at most 30 in
// magnitude, where half an ulp is 1.9e-6. Each addition rounds by that, and each of the terms of an increment by about the same, so the
// sum of the roundings is at most about 240 * 4 * 1.9e-6, which is 1.8e-3, and the bound is 3e-3.
//
// Tolerance of the filter case. The old filter has a state F with F(k) = F(k-1) + p (x(k-1) - F(k-1)), forward Euler, where x = Kd e and
// p = N Ts. The new one is the backward-Euler low-pass y(k) = (p x(k) + y(k-1)) / (1 + p), and both derivatives are N (x - state), so
// they differ by N (y - F). That difference is the convolution of x with g(j) - f(j), where g(j) = p/(1+p) a^j and f(j) = p (1-p)^(j-1)
// (f(0) = 0), with a = 1/(1+p). With |x| at most Kd max|e|, |y - F| is at most S Kd max|e|, where S is the sum of |g(j) - f(j)| over j;
// the test sums it. The integral differs by Ki Ts e(k) at most, since the old one lags one step and the difference does not accumulate.
// Both forms clamp their output to the limits, and a clamp does not enlarge a difference (it is 1-Lipschitz). The bound is
// N Kd max|e| S + Ki Ts max|e|, with max|e| the largest golden error (9.6875).


namespace {


struct Inputs {
	float feedbackLow;
	float feedbackHigh;
	float referenceLow;
	float referenceHigh;
	int feedbackSalt;
	int referenceSalt;
	bool zeroFrequency;
	bool frozen;
};


struct Sequences {
	float output[PidGolden::steps];
	float error[PidGolden::steps];
	int fires[PidGolden::steps];
};


int eventCalls = 0;


void OnEvent() {
	eventCalls++;
}


// Runs a controller on the golden inputs. A variable-rate controller takes the frequency of the case, a freezable one the freeze window.
template<typename PidController>
Sequences Replay(PidController& pid, const Inputs& in) {
	Sequences result;
	eventCalls = 0;
	int callsBefore = 0;

	for (int k = 0; k < PidGolden::steps; ++k) {
		float feedback = PidGolden::Wave(k, in.feedbackSalt, in.feedbackLow, in.feedbackHigh);
		float reference = PidGolden::Wave(k, in.referenceSalt, in.referenceLow, in.referenceHigh);

		if constexpr (PidController::template Has<PID::Tag::VariableRate>) {
			pid.SetSamplingFrequency(1000);
		}
		if constexpr (PidController::template Has<PID::Tag::Freezable>) {
			// A stop is a freeze: a frozen controller keeps its output and state, as a zero rate did before a zero rate was refused.
			pid.SetFrozen((in.frozen && k >= 100 && k < 150) || (in.zeroFrequency && k % 7 == 3));
		}

		pid.SetFeedback(feedback).SetReference(reference).Resolve();

		result.output[k] = pid.Get();
		result.error[k] = pid.GetLastError();
		result.fires[k] = eventCalls - callsBefore;
		callsBefore = eventCalls;
	}

	return result;
}


void CheckSequence(const float* actual, const float* expected, double tolerance, const char* name) {
	for (int k = 0; k < PidGolden::steps; ++k) {
		bool near = std::fabs(static_cast<double>(actual[k]) - static_cast<double>(expected[k])) <= tolerance;
		VHAL_CHECK(near);
		if (!near) {
			std::fprintf(stderr, "%s differs at step %d: %.9g, expected %.9g\n", name, k, static_cast<double>(actual[k]),
				static_cast<double>(expected[k]));
			return;
		}
	}
}


constexpr double Absolute = 1e-4;


double MaxAbs(const float* values) {
	double largest = 0.0;
	for (int k = 0; k < PidGolden::steps; ++k) {
		double magnitude = std::fabs(static_cast<double>(values[k]));
		if (magnitude > largest) {
			largest = magnitude;
		}
	}
	return largest;
}


void CheckPi() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(1.5f).Integral(2.0f).OutputLimits(-10.0f, 10.0f).TrackError().FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 1, 2, false, false });
	CheckSequence(s.output, PidGolden::piOutput, Absolute, "pi");
	CheckSequence(s.error, PidGolden::piError, Absolute, "pi error");
}


void CheckPid() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(2.0f)
			.Integral(1.0f)
			.Derivative(0.05f)
			.OutputLimits(-50.0f, 50.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 3, 4, false, false });
	CheckSequence(s.output, PidGolden::pidOutput, Absolute, "pid");
	CheckSequence(s.error, PidGolden::pidError, Absolute, "pid error");
}


void CheckIntegratorLimit() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(0.5f)
			.Integral(3.0f)
			.IntegratorLimits(-0.5f, 0.5f)
			.OutputLimits(-100.0f, 100.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -2.0f, 2.0f, -2.0f, 2.0f, 5, 6, false, false });
	CheckSequence(s.output, PidGolden::integrator_limitOutput, Absolute, "integrator_limit");
	CheckSequence(s.error, PidGolden::integrator_limitError, Absolute, "integrator_limit error");
}


void CheckRoll() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.2f)
			.OutputLimits(-180.0f, 180.0f)
			.CyclicInput(0.0f, 360.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { 0.0f, 360.0f, 0.0f, 360.0f, 7, 8, false, false });
	CheckSequence(s.output, PidGolden::rollOutput, Absolute, "roll");
	CheckSequence(s.error, PidGolden::rollError, Absolute, "roll error");
}


void CheckRollDeadZone() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.2f)
			.OutputLimits(-180.0f, 180.0f)
			.CyclicInput(10.0f, 370.0f)
			.DeadZone(85.0f, 95.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { 10.0f, 370.0f, 10.0f, 370.0f, 9, 10, false, false });
	CheckSequence(s.output, PidGolden::roll_dead_zoneOutput, Absolute, "roll_dead_zone");
	CheckSequence(s.error, PidGolden::roll_dead_zoneError, Absolute, "roll_dead_zone error");
}


void CheckRollDeadZoneThrough() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.2f)
			.OutputLimits(-180.0f, 180.0f)
			.CyclicInput(10.0f, 370.0f)
			.DeadZoneClamped(85.0f, 95.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { 10.0f, 370.0f, 10.0f, 370.0f, 11, 12, false, false });
	CheckSequence(s.output, PidGolden::roll_dead_zone_throughOutput, Absolute, "roll_dead_zone_through");
	CheckSequence(s.error, PidGolden::roll_dead_zone_throughError, Absolute, "roll_dead_zone_through error");
}


void CheckInverted() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.5f)
			.Inverted()
			.OutputLimits(-10.0f, 10.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 13, 14, false, false });
	CheckSequence(s.output, PidGolden::invertedOutput, Absolute, "inverted");
	CheckSequence(s.error, PidGolden::invertedError, Absolute, "inverted error");
}


void CheckFrozen() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(1.0f)
			.OutputLimits(-10.0f, 10.0f)
			.Freezable()
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 15, 16, false, true });
	CheckSequence(s.output, PidGolden::frozenOutput, Absolute, "frozen");
	CheckSequence(s.error, PidGolden::frozenError, Absolute, "frozen error");
}


void CheckZeroFrequency() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(1.0f)
			.OutputLimits(-10.0f, 10.0f)
			.VariableRate()
			.Freezable()
			.TrackError();
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 17, 18, true, false });
	CheckSequence(s.output, PidGolden::zero_frequencyOutput, Absolute, "zero_frequency");
	CheckSequence(s.error, PidGolden::zero_frequencyError, Absolute, "zero_frequency error");
}


void CheckFilter() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(1.0f)
			.Derivative(0.5f)
			.DerivativeFilter(20.0f)
			.OutputLimits(-50.0f, 50.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 19, 20, false, false });

	double maxError = MaxAbs(PidGolden::filterError);
	double ts = 0.001;
	double n = 20.0;
	double kd = 0.5;
	double ki = 1.0;
	double p = n * ts;
	double a = 1.0 / (1.0 + p);
	double kernel = 0.0;
	for (int j = 0; j < 5000; ++j) {
		double backward = p / (1.0 + p) * std::pow(a, j);
		double forward = j == 0 ? 0.0 : p * std::pow(1.0 - p, j - 1);
		kernel += std::fabs(backward - forward);
	}
	double tolerance = n * kd * maxError * kernel + ki * ts * maxError;

	CheckSequence(s.output, PidGolden::filterOutput, tolerance, "filter");
	CheckSequence(s.error, PidGolden::filterError, Absolute, "filter error");
}


// The derivative on measurement with the reference at zero: -Kd dy/dt equals the derivative on the error, so the old class's output is
// reproduced, and the error is the feedback reversed.
void CheckDerivativeOnMeasurement() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(1.0f)
			.Derivative(0.001f)
			.DerivativeOnMeasurement()
			.OutputLimits(-50.0f, 50.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, 0.0f, 0.0f, 23, 24, false, false });
	CheckSequence(s.output, PidGolden::derivativeMeasurementOutput, Absolute, "derivative on measurement");
	for (int k = 0; k < PidGolden::steps; ++k) {
		VHAL_CHECK_NEAR(s.error[k], -static_cast<double>(PidGolden::Wave(k, 23, -5.0f, 5.0f)), Absolute);
	}
}


// Set-point weights of one (b = 1, c = 1): the proportional term and the derivative source are the plain error, so the PID golden holds.
void CheckSetpointWeightsOfOne() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(2.0f)
			.SetpointWeights(1.0f, 1.0f)
			.Integral(1.0f)
			.Derivative(0.05f)
			.OutputLimits(-50.0f, 50.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 3, 4, false, false });
	CheckSequence(s.output, PidGolden::pidOutput, Absolute, "set-point weights of one");
	CheckSequence(s.error, PidGolden::pidError, Absolute, "set-point weights of one error");
}


// The velocity form of the PID golden gains with D 0.001, unsaturated (see TestPidGolden's tolerance note and PidGolden.h).
void CheckVelocity() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(2.0f)
			.Integral(1.0f)
			.Derivative(0.001f)
			.Velocity()
			.OutputLimits(-1.0e6f, 1.0e6f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 3, 4, false, false });
	CheckSequence(s.output, PidGolden::velocityOutput, 3e-3, "velocity");
	CheckSequence(s.error, PidGolden::pidError, Absolute, "velocity error");
}


// Tracking that is not active: the position form is the PI golden.
void CheckTrackingInactive() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.5f)
			.Integral(2.0f)
			.OutputLimits(-10.0f, 10.0f)
			.Tracking()
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	pid.SetTracking(false, 0.0f);
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 1, 2, false, false });
	CheckSequence(s.output, PidGolden::piOutput, Absolute, "tracking inactive");
	CheckSequence(s.error, PidGolden::piError, Absolute, "tracking inactive error");
}


// A schedule whose rows hold the golden gains: at any schedule value the gains are those of the PID golden.
void CheckFlatGainSchedule() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<float>()
			.GainSchedule(PID::Table<float, 2>{{
				{0.0f, 2.0f, 1.0f, 0.05f},
				{100.0f, 2.0f, 1.0f, 0.05f}
			}})
			.OutputLimits(-50.0f, 50.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	PidController pid;
	pid.SetScheduleValue(37.0f);
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 3, 4, false, false });
	CheckSequence(s.output, PidGolden::pidOutput, Absolute, "flat gain schedule");
	CheckSequence(s.error, PidGolden::pidError, Absolute, "flat gain schedule error");
}


using UnsettledPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).Integral(0.5f).OutputLimits(-10.0f, 10.0f).Unsettled(-0.1f, 0.1f, 0.05f).TrackError()
		.FixedRate(1000);
}>;


int unsettledCalls = 0;


void OnUnsettled(UnsettledPid& self) {
	(void)self;
	unsettledCalls++;
}


// The unsettled event with the band [-0.1, 0.1] and 50 ms, on a feedback of 0.5 for 80 steps and 0 for 80, with the reference at zero.
// The event fires once per outside run that holds 50 steps: at steps 49 and 209, as the old class's destabilized event does.
void CheckUnsettledEvent() {
	UnsettledPid pid;
	pid.SetUnsettledHandler(UnsettledPid::Handler::Bind<&OnUnsettled>());
	for (int k = 0; k < PidGolden::steps; ++k) {
		float feedback = (k / 80) % 2 == 0 ? 0.5f : 0.0f;
		int callsBefore = unsettledCalls;
		pid.SetReference(0.0f).SetFeedback(feedback).Resolve();
		VHAL_CHECK_EQ(unsettledCalls - callsBefore, PidGolden::unsettledFires[k]);
	}
}


using EventPid = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.5f)
		.OutputLimits(-10.0f, 10.0f)
		.Settled(-0.1f, 0.1f, 0.05f)
		.TrackError()
		.FixedRate(1000);
}>;


void OnStabilized(EventPid& self) {
	(void)self;
	OnEvent();
}


// The stabilized event on a segment input: the reference is zero, and the feedback is inside the band [-0.1, 0.1] for 80 steps (0.06 times
// Wave(k, 25, -1, 1)) and outside it for 80 steps (0.5 plus 0.1 times Wave(k, 26, -1, 1)), alternating. The event fires once per inside run
// that holds 50 steps: at steps 49 and 209. The error is the feedback reversed.
void CheckStabilizedEvent() {
	EventPid pid;
	pid.SetSettledHandler(EventPid::Handler::Bind<&OnStabilized>());
	for (int k = 0; k < PidGolden::steps; ++k) {
		float feedback = (k / 80) % 2 == 0 ? 0.06f * PidGolden::Wave(k, 25, -1.0f, 1.0f) : 0.5f + 0.1f * PidGolden::Wave(k, 26, -1.0f, 1.0f);
		int callsBefore = eventCalls;
		pid.SetReference(0.0f).SetFeedback(feedback).Resolve();
		VHAL_CHECK_NEAR(pid.Get(), PidGolden::stabilizedSegmentOutput[k], Absolute);
		VHAL_CHECK_NEAR(pid.GetLastError(), -feedback, Absolute);
		VHAL_CHECK_EQ(eventCalls - callsBefore, PidGolden::stabilizedSegmentFires[k]);
	}
}


}


int main() {
	CheckPi();
	CheckPid();
	CheckIntegratorLimit();
	CheckRoll();
	CheckRollDeadZone();
	CheckRollDeadZoneThrough();
	CheckInverted();
	CheckFrozen();
	CheckZeroFrequency();
	CheckFilter();
	CheckStabilizedEvent();
	CheckDerivativeOnMeasurement();
	CheckSetpointWeightsOfOne();
	CheckVelocity();
	CheckTrackingInactive();
	CheckFlatGainSchedule();
	CheckUnsettledEvent();
	return VhalCheck::Finish("TestPidEquivalence");
}
