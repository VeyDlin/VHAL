#include <Utilities/Math/PID/Cascade.h>
#include <Utilities/Math/PID/Controller.h>
#include <VhalCheck.h>
#include <cmath>


// The examples of the PID wiki pages (.wiki/Common/Utilities/Math/PID/). Each example below is the code of its page, and this test compiles
// it; the checks are the values the page states. Every public member of the controller, the cascade and the table appears in one example.


namespace {


// ----- Builder.md: the smallest PI and the Proportional, Integral modules -----

using SpeedPi = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(0.5f)
		.Integral(10.0f)
		.FixedRate(1000);
}>;

void ExampleSmallestPi() {
	SpeedPi speed;
	speed.SetReference(1.0f).SetFeedback(0.5f).Resolve();
	VHAL_CHECK_NEAR(speed.Get(), 0.255, 1e-6);
}


// ----- Builder.md: SetpointWeights -----

using Weighted = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(2.0f)
		.SetpointWeights(0.5f, 1.0f)
		.FixedRate(1000);
}>;

void ExampleSetpointWeights() {
	Weighted weighted;
	weighted.SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(weighted.Get(), 0.5, 1e-6);
}


// ----- Builder.md: Derivative, DerivativeFilter, DerivativeOnMeasurement -----

using Filtered = PID::Controller<+[] {
	return PID::Builder<float>()
		.Derivative(0.5f)
		.DerivativeFilter(50.0f)
		.FixedRate(1000);
}>;

using OnMeasurement = PID::Controller<+[] {
	return PID::Builder<float>()
		.Derivative(0.5f)
		.DerivativeOnMeasurement()
		.FixedRate(1000);
}>;

void ExampleDerivatives() {
	Filtered filtered;
	filtered.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(filtered.Get(), 23.8095, 1e-3);

	OnMeasurement onMeasurement;
	onMeasurement.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(onMeasurement.Get(), 0.0, 1e-6);
}


// ----- Builder.md: Feedforward, Inverted, OutputLimits, OutputRateLimit, IntegratorLimits -----

using Limited = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(10.0f)
		.OutputLimits(-1.0f, 1.0f)
		.Feedforward()
		.Inverted()
		.FixedRate(1000);
}>;

using Ramped = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;

using Integrating = PID::Controller<+[] {
	return PID::Builder<float>()
		.Integral(1.0f)
		.IntegratorLimits(-0.2f, 0.2f)
		.FixedRate(1000);
}>;

void ExampleLimits() {
	// Inverted: the error is feedback minus reference, -0.75, so P = -7.5; the feedforward 0.5 gives -7, which saturates at -1.
	Limited limited;
	limited.SetFeedforward(0.5f).SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(limited.Get(), -1.0, 1e-6);

	Ramped ramped;
	ramped.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(ramped.Get(), 0.1, 1e-6);

	Integrating integrating;
	for (int step = 0; step < 1000; ++step) {
		integrating.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(integrating.Get(), 0.2, 1e-5);
}


// ----- Builder.md: ConditionalIntegration and BackCalculation -----

using Conditional = PID::Controller<+[] {
	return PID::Builder<float>()
		.Integral(1000.0f)
		.OutputLimits(-1.0f, 1.0f)
		.ConditionalIntegration()
		.FixedRate(1000);
}>;

using BackCalculated = PID::Controller<+[] {
	return PID::Builder<float>()
		.Integral(1000.0f)
		.OutputLimits(-1.0f, 1.0f)
		.BackCalculation(50.0f)
		.FixedRate(1000);
}>;

void ExampleAntiWindup() {
	Conditional conditional;
	conditional.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	conditional.Resolve();
	VHAL_CHECK_NEAR(conditional.Get(), 1.0, 1e-6);

	BackCalculated backCalculated;
	backCalculated.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(backCalculated.Get(), 1.0, 1e-6);

	// The integrator after one step is 5 - 50 * 0.001 * 4 = 4.8: read with the limits widened and the error zero.
	backCalculated.SetOutputLimits(-1000.0f, 1000.0f).SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(backCalculated.Get(), 4.8, 1e-4);
}


// ----- Builder.md: Tracking, Freezable, TrackError -----

using Tracked = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(1.0f)
		.Tracking()
		.Freezable()
		.TrackError()
		.FixedRate(1000);
}>;

void ExampleTrackingFreezeAndError() {
	Tracked tracked;
	tracked.SetTracking(true, 0.3f).SetReference(0.5f).SetFeedback(0.5f).Resolve();
	VHAL_CHECK_NEAR(tracked.Get(), 0.3, 1e-6);

	// Frozen: the step does not run, so the output and the last error of the tracked step (0.5 - 0.5 = 0) stay.
	tracked.SetTracking(false, 0.0f).SetFrozen(true).SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(tracked.Get(), 0.3, 1e-6);
	VHAL_CHECK_NEAR(tracked.GetLastError(), 0.0, 1e-6);
}


// ----- Builder.md: CyclicInput, DeadZone, DeadZoneClamped -----

using Angle = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.TrackError()
		.FixedRate(1000);
}>;

using AngleClamped = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZoneClamped(85.0f, 95.0f)
		.TrackError()
		.FixedRate(1000);
}>;

void ExampleCyclicInput() {
	Angle angle;
	angle.SetReference(10.0f).SetFeedback(350.0f).Resolve();
	VHAL_CHECK_NEAR(angle.Get(), 20.0, 1e-4);

	angle.SetReference(92.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(angle.GetLastError(), -265.0, 1e-3);

	AngleClamped clamped;
	clamped.SetReference(200.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(clamped.GetLastError(), 95.0, 1e-4);
}


// ----- Builder.md: Settled and Unsettled, with their handlers -----

using Settling = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Settled(-0.1f, 0.1f, 0.0055f)
		.Unsettled(-0.5f, 0.5f, 0.0025f)
		.FixedRate(1000);
}>;

int settledCalls = 0;
int unsettledCalls = 0;


void OnSettled(Settling& self) {
	(void)self;
	settledCalls++;
}


void OnUnsettled(Settling& self) {
	(void)self;
	unsettledCalls++;
}


void ExampleSettledEvents() {
	settledCalls = 0;
	unsettledCalls = 0;

	Settling settling;
	settling.SetSettledHandler(Settling::Handler::Bind<&OnSettled>());
	settling.SetUnsettledHandler(Settling::Handler::Bind<&OnUnsettled>());
	settling.SetSettledBand(-0.1f, 0.1f, 0.0055f).SetUnsettledBand(-0.5f, 0.5f, 0.0025f);

	for (int step = 0; step < 10; ++step) {
		settling.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(settledCalls, 1);
	VHAL_CHECK_EQ(unsettledCalls, 0);

	for (int step = 0; step < 5; ++step) {
		settling.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(unsettledCalls, 1);
}


// ----- Builder.md: GainSchedule and FixedRate, VariableRate -----

using Scheduled = PID::Controller<+[] {
	return PID::Builder<float>()
		.GainSchedule(PID::Table<float, 2>{{
			{0.0f, 1.0f, 0.0f, 0.0f},
			{100.0f, 3.0f, 0.0f, 0.0f}
		}})
		.VariableRate();
}>;

using Rated = PID::Controller<+[] {
	return PID::Builder<float>().Integral(1.0f).VariableRate();
}>;

void ExampleScheduleAndRate() {
	Scheduled scheduled;
	VHAL_CHECK(scheduled.SetSamplingFrequency(1000) == ResultStatus::ok);
	VHAL_CHECK(scheduled.SetScheduleValue(50.0f) == ResultStatus::ok);
	scheduled.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(scheduled.Get(), 2.0, 1e-6);

	Rated rated;
	rated.SetSamplingFrequency(500);
	for (int step = 0; step < 10; ++step) {
		rated.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(rated.Get(), 0.02, 1e-5);
}


// ----- Builder.md: Velocity -----

using Incremental = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(2.0f)
		.Integral(3.0f)
		.Velocity()
		.FixedRate(1000);
}>;

void ExampleVelocity() {
	Incremental incremental;
	// Five steps at an error of 0.1: the first adds 2 * 0.1 + 3 * 0.001 * 0.1 = 0.2003, and each later step adds 0.0003 (the error
	// does not change, so the proportional term adds nothing).
	for (int step = 1; step <= 5; ++step) {
		incremental.SetReference(0.1f).SetFeedback(0.0f).Resolve();
		VHAL_CHECK_NEAR(incremental.Get(), 0.2 + 0.0003 * step, 1e-6);
	}
	// The error is zero at the sixth step: the proportional term takes back 2 * 0.1, so the output is 0.2015 - 0.2 = 0.0015.
	incremental.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(incremental.Get(), 0.0015, 1e-6);
}


// ----- Controller.md: the run-time setters, Reset and the level of a single controller -----

using Tuned = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(1.0f)
		.Derivative(0.0f)
		.OutputLimits(-10.0f, 10.0f)
		.IntegratorLimits(-5.0f, 5.0f)
		.FixedRate(1000);
}>;

void ExampleRunTimeSetters() {
	Tuned tuned;
	VHAL_CHECK(tuned.SetProportional(2.0f) == ResultStatus::ok);
	tuned.SetIntegral(0.5f);
	tuned.SetDerivative(0.1f);
	tuned.SetOutputLimits(-4.0f, 4.0f).SetIntegratorLimits(-1.0f, 1.0f);
	tuned.SetReference(3.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(tuned.Get(), 4.0, 1e-6);

	tuned.Reset();
	VHAL_CHECK_NEAR(tuned.Get(), 0.0, 1e-6);

	tuned.Level<0>().SetFeedback(0.0f);
	VHAL_CHECK_NEAR(Tuned::FixedRate(), 1000.0, 1e-6);
	static_assert(Tuned::Has<PID::Tag::Integral>);
	static_assert(!Tuned::Has<PID::Tag::Freezable>);
}


// ----- Controller.md: the largest configuration, with every setter of its modules -----

using Loop = PID::Controller<+[] {
	return PID::Builder<float>()
		.DerivativeFilter(50.0f)
		.DerivativeOnMeasurement()
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(50.0f)
		.IntegratorLimits(-5.0f, 5.0f)
		.BackCalculation(0.5f)
		.Feedforward()
		.Inverted()
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.Tracking()
		.Settled(-0.1f, 0.1f, 0.5f)
		.Unsettled(-0.5f, 0.5f, 0.3f)
		.GainSchedule(PID::Table<float, 3>{{
			{0.0f, 1.0f, 0.1f, 0.0f},
			{50.0f, 2.0f, 0.2f, 0.0f},
			{100.0f, 3.0f, 0.3f, 0.0f}
		}})
		.VariableRate()
		.Freezable()
		.TrackError();
}>;

int loopSettledCalls = 0;


void OnLoopSettled(Loop& self) {
	(void)self;
	loopSettledCalls++;
}


void ExampleLargestConfiguration() {
	loopSettledCalls = 0;

	Loop loop;
	loop.SetSettledHandler(Loop::Handler::Bind<&OnLoopSettled>());
	loop.SetFeedforward(0.0f);
	VHAL_CHECK(loop.SetScheduleValue(40.0f) == ResultStatus::ok);
	VHAL_CHECK(loop.SetSamplingFrequency(1000) == ResultStatus::ok);
	loop.SetOutputLimits(-10.0f, 10.0f).SetIntegratorLimits(-5.0f, 5.0f);
	loop.SetTracking(false, 0.0f).SetFrozen(false);
	loop.SetSettledBand(-0.1f, 0.1f, 0.5f).SetUnsettledBand(-0.5f, 0.5f, 0.3f);
	loop.SetFeedback(0.0f).SetReference(0.0f).Resolve();
	VHAL_CHECK_NEAR(loop.GetLastError(), 0.0, 1e-6);
	VHAL_CHECK_EQ(loopSettledCalls, 0);
}


// ----- GainTable.md -----

using TableGains = PID::Table<float, 3>;

constexpr TableGains gainRows = {{
	{0.0f, 1.0f, 0.1f, 0.0f},
	{50.0f, 2.0f, 0.2f, 0.0f},
	{100.0f, 3.0f, 0.3f, 0.0f}
}};

void ExampleGainTable() {
	VHAL_CHECK_NEAR(gainRows.rows[1].proportional, 2.0, 1e-6);
}


// ----- Cascade.md -----

using CascadePosition = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(3.0f)
		.Integral(0.2f)
		.Derivative(0.05f)
		.DerivativeFilter(40.0f)
		.OutputLimits(-100.0f, 100.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.VariableRate();
}>;

using CascadeSpeed = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).Integral(10.0f).OutputLimits(-20.0f, 20.0f).VariableRate();
}>;

using CascadeCurrent = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(5.0f)
		.Integral(500.0f)
		.IntegratorLimits(-2.0f, 2.0f)
		.OutputLimits(-12.0f, 12.0f)
		.OutputRateLimit(2000.0f)
		.VariableRate();
}>;

using Drive = PID::Cascade<CascadePosition, PID::Cascade<CascadeSpeed, CascadeCurrent, 4>, 10>;

Drive drive;


void Tick(float angle, float speedRpm, float amps, float targetAngle) {
	drive.Level<0>().SetFeedback(angle);
	drive.Level<1>().SetFeedback(speedRpm);
	drive.Level<2>().SetFeedback(amps);
	drive.SetReference(targetAngle);
	drive.Resolve();
}


void ExampleCascade() {
	drive.SetTickFrequency(4000);
	// The target 90 is in the dead zone [85, 95], so the reference becomes 85; the position output 3 * 85 saturates at 100.
	Tick(0.0f, 0.0f, 0.0f, 90.0f);
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 100.0, 1e-4);
	drive.Reset();
	VHAL_CHECK_NEAR(drive.Get(), 0.0, 1e-6);
}


// ----- README.md: the smallest controller and its function -----

SpeedPi speed;

float SpeedStep(float feedback, float reference) {
	speed.SetFeedback(feedback).SetReference(reference).Resolve();
	return speed.Get();
}


void ExampleReadme() {
	VHAL_CHECK_NEAR(SpeedStep(0.5f, 1.0f), 0.255, 1e-6);
}


// ----- The loop of the FOC example -----

using CurrentPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(5.0f).Integral(500.0f).OutputLimits(-12.0f, 12.0f).FixedRate(20000);
}>;

void ExampleMigratedCurrentLoop() {
	CurrentPid pid;
	pid.SetFeedback(0.0f).SetReference(1.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 5.025, 1e-5);
}


}


int main() {
	ExampleSmallestPi();
	ExampleSetpointWeights();
	ExampleDerivatives();
	ExampleLimits();
	ExampleAntiWindup();
	ExampleTrackingFreezeAndError();
	ExampleCyclicInput();
	ExampleSettledEvents();
	ExampleScheduleAndRate();
	ExampleVelocity();
	ExampleRunTimeSetters();
	ExampleLargestConfiguration();
	ExampleGainTable();
	ExampleCascade();
	ExampleReadme();
	ExampleMigratedCurrentLoop();
	return VhalCheck::Finish("TestPidWikiExamples");
}
