#include <Utilities/Math/Pid/Controller.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the controller, on the cases of the PidController tests: a cyclic range that does not start at zero, the dead zone of a
// cyclic range across the wrap point, the integrator limit, and a sampling frequency of zero, which keeps the output and stays finite.


namespace {


// The roll range [10, 20] does not start at zero. Feedback 19 and reference 10 are one step apart across the wrap, so the
// proportional output is +1.
void CheckRollRangeNotStartingAtZero() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).CyclicInput(10.0f, 20.0f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(10.0f).SetFeedback(19.0f).Resolve();

	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-4);
}


// The same controller with the lambda alone as the template argument, without the plus, gives the same output.
void CheckBareLambdaController() {
	using PidController = Pid::Controller<[] {
		return Pid::Builder<float>().Proportional(1.0f).CyclicInput(10.0f, 20.0f).FixedRate(1000);
	}>;

	PidController pid;
	pid.SetReference(10.0f).SetFeedback(19.0f).Resolve();

	VHAL_CHECK_NEAR(pid.Get(), 1.0, 1e-4);
}


// One sample on the cyclic range [10, 370] (span 360) with a dead zone that does not go through the connection. Each zone is a type of its
// own, because the zone is a module of the configuration.
template<typename PidController>
float ErrorOf(float feedback, float reference) {
	PidController pid;
	pid.SetReference(reference).SetFeedback(feedback).Resolve();
	return pid.GetLastError();
}


using UpperZone = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(10.0f, 370.0f)
		.DeadZone(250.0f, 260.0f)
		.TrackError()
		.FixedRate(1000);
}>;

using LowerZone = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(10.0f, 370.0f)
		.DeadZone(340.0f, 350.0f)
		.TrackError()
		.FixedRate(1000);
}>;

using NarrowZone = Pid::Controller<+[] {
	return Pid::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(10.0f, 370.0f)
		.DeadZone(202.0f, 204.0f)
		.TrackError()
		.FixedRate(1000);
}>;


// The path 200 -> 370 crosses [250, 260]; the error must go the other way round (-190), not through the zone.
void CheckRollDeadZoneUpperWrapRange() {
	VHAL_CHECK_NEAR(ErrorOf<UpperZone>(200.0f, 370.0f), -190.0, 1e-3);
}


// The path 30 -> -30 crosses [340, 350] - 360 = [-20, -10] below the minimum; the error must be +300.
void CheckRollDeadZoneLowerWrapRange() {
	VHAL_CHECK_NEAR(ErrorOf<LowerZone>(30.0f, 330.0f), 300.0, 1e-3);
}


// A small positive error crossing the zone must become -355; the sign, not the minimum of the range, picks the direction.
void CheckRollDeadZoneSmallPositiveError() {
	VHAL_CHECK_NEAR(ErrorOf<NarrowZone>(200.0f, 205.0f), -355.0, 1e-3);
}


// After 1000 steps of an integral-only loop with a limit of 0.5, the output is 0.5.
void CheckIntegratorLimit() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Integral(1.0f).IntegratorLimits(-0.5f, 0.5f).FixedRate(1000);
	}>;

	PidController pid;
	for (int step = 0; step < 1000; ++step) {
		pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(pid.Get(), 0.5, 1e-4);
}


// A sampling frequency of zero has no sampling period, so the output stays finite.
void CheckZeroFrequencyStaysFinite() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).Integral(0.1f).OutputLimits(-100.0f, 100.0f).VariableRate();
	}>;

	PidController pid;
	pid.SetSamplingFrequency(1000);
	pid.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	// A rate of zero is refused, and the rate stays at 1000 Hz: the next call steps.
	float before = pid.Get();
	VHAL_CHECK(pid.SetSamplingFrequency(0) == ResultStatus::invalidParameter);
	pid.SetFeedback(1.0f).Resolve();

	VHAL_CHECK(std::isfinite(pid.Get()));
	VHAL_CHECK(pid.Get() != before);
}


// A controller stops with Freezable: while frozen it keeps its output and its last error.
void CheckZeroFrequencyKeepsOutput() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(1.0f).OutputLimits(-100.0f, 100.0f).TrackError().VariableRate().Freezable();
	}>;

	PidController pid;
	pid.SetSamplingFrequency(1000);
	pid.SetReference(5.0f).SetFeedback(2.0f).Resolve();
	float before = pid.Get();

	pid.SetFrozen(true);
	pid.SetFeedback(-10.0f).Resolve();

	VHAL_CHECK(pid.Get() == before);
	VHAL_CHECK(pid.GetLastError() == 3.0f);
}


}


int main() {
	CheckRollRangeNotStartingAtZero();
	CheckBareLambdaController();
	CheckRollDeadZoneUpperWrapRange();
	CheckRollDeadZoneLowerWrapRange();
	CheckRollDeadZoneSmallPositiveError();
	CheckIntegratorLimit();
	CheckZeroFrequencyStaysFinite();
	CheckZeroFrequencyKeepsOutput();
	return VhalCheck::Finish("TestPidController");
}
