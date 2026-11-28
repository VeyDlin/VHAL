#include <Utilities/Math/PID/Controller.h>
#include "PidGolden.h"
#include <VhalCheck.h>
#include <cmath>
#include <cstdio>


// The PID::Controller configurations of the PidController cases reproduce the golden sequences of PidGolden.h within the tolerances below.
// The sampling time is 1 ms in every case.
//
// Tolerance of the cases without a derivative filter: 1e-4 absolute. Outputs and errors are within 180 in magnitude, where a float ulp
// is 1.5e-5. The new arithmetic differs from PidController in rounding only (the sampling time multiplies where PidController divided by
// the frequency), and the integrator, the only accumulator, takes at most 240 such roundings.
//
// Tolerance of the filter case: the filter of PidController (PidController.h:553-584) differs in two ways, and the bound is the sum of
// both. (a) Its integral lags one step: the integral of step k holds the error of step k - 1, so the difference is Ki Ts |e| at most.
// (b) Its filter is forward Euler on the state, the new one backward Euler (the LowPassFilter of the filter module), so the filtered derivative differs by
// about 2 N Ts of its bound 2 N Kd max|e|. The bound is 2 N Ts (2 N Kd max|e|) + Ki Ts max|e|, with max|e| the largest golden error.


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
template<typename Pid>
Sequences Replay(Pid& pid, const Inputs& in) {
	Sequences result;
	eventCalls = 0;
	int callsBefore = 0;

	for (int k = 0; k < PidGolden::steps; ++k) {
		float feedback = PidGolden::Wave(k, in.feedbackSalt, in.feedbackLow, in.feedbackHigh);
		float reference = PidGolden::Wave(k, in.referenceSalt, in.referenceLow, in.referenceHigh);

		if constexpr (Pid::template Has<PID::Tag::VariableRate>) {
			pid.SetSamplingFrequency(in.zeroFrequency && k % 7 == 3 ? 0 : 1000);
		}
		if constexpr (Pid::template Has<PID::Tag::Freezable>) {
			pid.SetFrozen(in.frozen && k >= 100 && k < 150);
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
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(1.5f).Integral(2.0f).OutputLimits(-10.0f, 10.0f).TrackError().FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 1, 2, false, false });
	CheckSequence(s.output, PidGolden::piOutput, Absolute, "pi");
	CheckSequence(s.error, PidGolden::piError, Absolute, "pi error");
}


void CheckPid() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(2.0f)
			.Integral(1.0f)
			.Derivative(0.05f)
			.OutputLimits(-50.0f, 50.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 3, 4, false, false });
	CheckSequence(s.output, PidGolden::pidOutput, Absolute, "pid");
	CheckSequence(s.error, PidGolden::pidError, Absolute, "pid error");
}


void CheckIntegratorLimit() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(0.5f)
			.Integral(3.0f)
			.IntegratorLimits(-0.5f, 0.5f)
			.OutputLimits(-100.0f, 100.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { -2.0f, 2.0f, -2.0f, 2.0f, 5, 6, false, false });
	CheckSequence(s.output, PidGolden::integrator_limitOutput, Absolute, "integrator_limit");
	CheckSequence(s.error, PidGolden::integrator_limitError, Absolute, "integrator_limit error");
}


void CheckRoll() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.2f)
			.OutputLimits(-180.0f, 180.0f)
			.CyclicInput(0.0f, 360.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { 0.0f, 360.0f, 0.0f, 360.0f, 7, 8, false, false });
	CheckSequence(s.output, PidGolden::rollOutput, Absolute, "roll");
	CheckSequence(s.error, PidGolden::rollError, Absolute, "roll error");
}


void CheckRollDeadZone() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.2f)
			.OutputLimits(-180.0f, 180.0f)
			.CyclicInput(10.0f, 370.0f)
			.DeadZone(85.0f, 95.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { 10.0f, 370.0f, 10.0f, 370.0f, 9, 10, false, false });
	CheckSequence(s.output, PidGolden::roll_dead_zoneOutput, Absolute, "roll_dead_zone");
	CheckSequence(s.error, PidGolden::roll_dead_zoneError, Absolute, "roll_dead_zone error");
}


void CheckRollDeadZoneThrough() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.2f)
			.OutputLimits(-180.0f, 180.0f)
			.CyclicInput(10.0f, 370.0f)
			.DeadZoneClamped(85.0f, 95.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { 10.0f, 370.0f, 10.0f, 370.0f, 11, 12, false, false });
	CheckSequence(s.output, PidGolden::roll_dead_zone_throughOutput, Absolute, "roll_dead_zone_through");
	CheckSequence(s.error, PidGolden::roll_dead_zone_throughError, Absolute, "roll_dead_zone_through error");
}


void CheckInverted() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(0.5f)
			.Inverted()
			.OutputLimits(-10.0f, 10.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 13, 14, false, false });
	CheckSequence(s.output, PidGolden::invertedOutput, Absolute, "inverted");
	CheckSequence(s.error, PidGolden::invertedError, Absolute, "inverted error");
}


void CheckFrozen() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(1.0f)
			.OutputLimits(-10.0f, 10.0f)
			.Freezable()
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 15, 16, false, true });
	CheckSequence(s.output, PidGolden::frozenOutput, Absolute, "frozen");
	CheckSequence(s.error, PidGolden::frozenError, Absolute, "frozen error");
}


void CheckZeroFrequency() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(1.0f)
			.OutputLimits(-10.0f, 10.0f)
			.VariableRate()
			.TrackError();
	}>;
	Pid pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 17, 18, true, false });
	CheckSequence(s.output, PidGolden::zero_frequencyOutput, Absolute, "zero_frequency");
	CheckSequence(s.error, PidGolden::zero_frequencyError, Absolute, "zero_frequency error");
}


void CheckFilter() {
	using Pid = PID::Controller<+[] {
		return PID::Builder<float>()
			.Proportional(1.0f)
			.Integral(1.0f)
			.Derivative(0.5f)
			.DerivativeFilter(20.0f)
			.OutputLimits(-50.0f, 50.0f)
			.TrackError()
			.FixedRate(1000);
	}>;
	Pid pid;
	Sequences s = Replay(pid, { -5.0f, 5.0f, -5.0f, 5.0f, 19, 20, false, false });

	double maxError = MaxAbs(PidGolden::filterError);
	double ts = 0.001;
	double n = 20.0;
	double kd = 0.5;
	double ki = 1.0;
	double tolerance = 2.0 * (n * ts) * (2.0 * n * kd * maxError) + ki * ts * maxError;

	CheckSequence(s.output, PidGolden::filterOutput, tolerance, "filter");
	CheckSequence(s.error, PidGolden::filterError, Absolute, "filter error");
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


void CheckStabilizedEvent() {
	EventPid pid;
	pid.SetSettledHandler(EventPid::Handler::Bind<&OnStabilized>());
	Sequences s = Replay(pid, { -0.05f, 0.05f, -0.2f, 0.2f, 21, 22, false, false });
	CheckSequence(s.output, PidGolden::stabilized_eventOutput, Absolute, "stabilized_event");
	CheckSequence(s.error, PidGolden::stabilized_eventError, Absolute, "stabilized_event error");
	for (int k = 0; k < PidGolden::steps; ++k) {
		VHAL_CHECK_EQ(s.fires[k], PidGolden::stabilizedFires[k]);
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
	return VhalCheck::Finish("TestPidEquivalence");
}
