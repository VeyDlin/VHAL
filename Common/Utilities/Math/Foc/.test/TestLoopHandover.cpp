#include "FOCCheck.h"
#include <Utilities/Math/Foc/Loop.h>
#include <Utilities/Math/Foc/MeasuredAngle.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <limits>
#include <type_traits>
#include <vector>


// Host checks of the angle handover (Handover): an open-loop start (OpenLoop at 20 kHz) joined to a scripted run source (AbsoluteSensor,
// whose mechanical angle the test sets each tick), with a speed PI and the decoupling of CurrentLoop. The run source is the start
// source's angle less a quarter turn, so the load-angle offset is 0.25 turn and the two sources have the same speed.
//
// Configuration: 20 turns per second per tick of 1/20000 s, the ramp at 400 turns per second squared, the handover at 20 turns per second,
// a tolerance of 4 turns per second, a speed window of 20 ticks, 5 agreeing ticks, a join of 200 ticks.
//
// The checks, each with the derivation of its bound.
// (A) The ramp. The open loop's frequency in turns per second after the n-th starting tick is n acceleration / sampleRate, up to the
//     handover speed. The increment is an integer count of 2^-32 turn per tick, so it is rounded by at most half a unit: half a unit
//     times the sample rate, 2^-33 * 20000 = 2.4e-6 turn per second, for every number type. The float ramp step (one addition per tick of
//     a value at most 1e-3 turn per tick, error at most 2^-34 turn per tick each) accumulates over 1000 additions to
//     1000 * 2^-34 * 20000 = 1.2e-3 turn per second. The bound is 2e-3 turn per second for float and IQ<24>, and 3e-6 for double.
// (B) The join. In each tick, the joined angle, the measured angle (MeasuredAngle) and the run angle are the angle the speed differentiates:
//     - the start angle of the join tick is the joined angle: the joined angle there equals the start angle, to 4e-7 turn (float and
//       IQ24 rounding of the offset and the product; the derivation is at the bound below);
//     - the joined angle's step per tick is the run step less offset / joinTicks, to 4e-7 turn (two values each to about 1e-7, the
//       product of the offset and the fraction);
//     - the measured angle's step per tick equals the run's step, to 2e-7 turn (one rounding of each value of the measured angle: the
//       sum with the offset is rounded once in float, exact in IQ24 as a raw sum);
//     - the decoupling's previous angle has the same steps, to 2e-7;
//     - the speed of each period (SpeedLoop's GetSpeed at a period end) is the sum of the run's steps over the period, to 1e-5 turn per
//       period (forty steps of 2e-7 each, 8e-6 in all).
//     Double rounds nothing: 1e-12 for each.
// (C) The speed controller is held and then released at the first period end after the join starts; the iq at the release is the held
//     start current, 0.2, exactly, so the bound is 1e-6 (the one rounding of the value into T).
// (D) The rule. The join happens at the speed window in which the start speed reaches the handover speed, agreeTicks ticks after the
//     first such window: exactly, since the speed changes only at window ends and the run speed matches the start speed.
// (E) A stationary run source (its speed is zero): the speeds differ by more than the tolerance once the ramp passes 4 turns per second, so
//     the rule never holds, and the loop fails at timeoutTicks, stops, and restores the user's references.
// (F) StartHandover refusals: NaN and zero are invalidParameter, a magnitude of half a turn per tick or more is outOfRange, and a refusal
//     leaves the procedure as it was.
// (G) Start and Reset: Start runs the procedure again, and Reset puts it back to not started, with the references back to zero.
// (H) Without a speed loop, the user's iq is restored at the join, and the id at the join too.
namespace {


constexpr double sampleRate = 20000.0;
constexpr uint32 speedRatio = 40;
constexpr double quarterTurn = 0.25;
constexpr int joinTicksCount = 200;


constexpr Foc::HandoverConfig HandoverTestConfig() {
	return Foc::HandoverConfig{
		.startCurrent = 0.2,
		.acceleration = 400.0,
		.handoverSpeed = 20.0,
		.speedTolerance = 4.0,
		.measureRatio = 20,
		.agreeTicks = 5,
		.joinTicks = joinTicksCount,
		.timeoutTicks = 3000
	};
}


// The bound of an angle difference or a joined angle, per number type.
template<typename T>
constexpr double StepBound();
template<>
constexpr double StepBound<float>() {
	return 4e-7;
}
template<>
constexpr double StepBound<double>() {
	return 1e-12;
}
template<>
constexpr double StepBound<IQ<24, 64>>() {
	return 4e-7;
}


template<typename T>
constexpr double DiffBound();
template<>
constexpr double DiffBound<float>() {
	return 2e-7;
}
template<>
constexpr double DiffBound<double>() {
	return 1e-12;
}
template<>
constexpr double DiffBound<IQ<24, 64>>() {
	return 2e-7;
}


template<typename T>
constexpr double SpeedBound();
template<>
constexpr double SpeedBound<float>() {
	return 1e-5;
}
template<>
constexpr double SpeedBound<double>() {
	return 1e-12;
}
template<>
constexpr double SpeedBound<IQ<24, 64>>() {
	return 1e-5;
}


// The bound of the ramp's frequency in turns per second (A): 2.4e-6 for the increment's rounding, and 1.2e-3 for the float ramp's sum.
template<typename T>
constexpr double RampBound() {
	if constexpr (std::is_same_v<T, double>) {
		return 3e-6;
	} else {
		return 2e-3;
	}
}


// The fraction of a turn of a double, in [0, 1).
double Fraction(double turns) {
	return turns - std::floor(turns);
}


// A difference of two angles in turns, wrapped to [-1/2, 1/2).
double WrappedDifference(double later, double earlier) {
	double difference = later - earlier;
	if (difference >= 0.5) {
		difference -= 1.0;
	}
	if (difference < -0.5) {
		difference += 1.0;
	}
	return difference;
}


// The run source's angle of the tick: the open loop's angle of this tick (its phase after the increment the handover set on the last
// tick), less the quarter turn. The loop's own start angle is the same value, which the checks read back.
template<typename T, typename Loop>
T RunAngleOf(Loop& loop, T& start) {
	const Foc::Tag::OpenLoop::Data<T, typename Loop::Config>& open = Foc::LoopAccess::template ConstDataOf<Foc::Tag::OpenLoop>(loop);
	start = Foc::Tag::OpenLoop::Turns<T>(open.phase + open.increment);
	return FocCheck::FromDouble<T>(Fraction(FocCheck::ToDouble(start) - quarterTurn));
}


// The joined-angle scenario in one direction: the checks (B), (C) and (D).
template<typename T>
void JoinChecks(const char* name, double direction) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.2f).Integral(0.5f).Tracking().FixedRate(500);
	}>;
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.template SpeedLoop<PidController>(speedRatio)
			.Decoupling(0.001, 0.0015, 0.005, 20000.0, 24.0)
			.SinePwm();
	}>;
	using CurrentTag = typename Drive::Config::template Found<Foc::Tag::CurrentLoop>;
	using Chain = typename Drive::Config;

	Drive loop;
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(direction * 20.0)) == ResultStatus::ok, name, __LINE__);

	const int steps = 1500;
	int orderErrors = 0;
	std::vector<double> run(steps, 0.0);
	std::vector<double> start(steps, 0.0);
	std::vector<double> joined(steps, 0.0);
	std::vector<double> measured(steps, 0.0);
	std::vector<double> previous(steps, 0.0);
	std::vector<double> speed(steps, 0.0);
	std::vector<double> startSpeed(steps, 0.0);
	std::vector<bool> holdIq(steps, false);
	std::vector<Foc::HandoverPhase> phase(steps, Foc::HandoverPhase::starting);
	std::vector<double> iq(steps, 0.0);
	std::vector<double> frequency(steps, 0.0);

	for (int t = 0; t < steps; t++) {
		T startT = T(0);
		T runT = RunAngleOf<T>(loop, startT);
		loop.SetMechanicalAngle(runT).SetPhaseCurrents(T(0), T(0)).Resolve();
		run[t] = FocCheck::ToDouble(runT);
		start[t] = FocCheck::ToDouble(startT);
		joined[t] = FocCheck::ToDouble(Foc::LoopAccess::State(loop).theta);
		const Foc::Tag::Handover::Data<T, Chain>& handover = Foc::LoopAccess::template ConstDataOf<Foc::Tag::Handover>(loop);
		const Foc::Tag::OpenLoop::Data<T, Chain>& open = Foc::LoopAccess::template ConstDataOf<Foc::Tag::OpenLoop>(loop);
		// The order of the roles: the start angle this tick is the one the handover read, so it is the phase the open loop has now.
		if (FocCheck::ToDouble(Foc::Tag::OpenLoop::Turns<T>(open.phase)) != start[t]) {
			orderErrors++;
		}
		measured[t] = FocCheck::ToDouble(Foc::MeasuredAngle<Chain>(Foc::LoopAccess::State(loop), loop));
		previous[t] = FocCheck::ToDouble(Foc::LoopAccess::template ConstDataOf<CurrentTag>(loop).previous);
		speed[t] = FocCheck::ToDouble(loop.GetSpeed());
		startSpeed[t] = FocCheck::ToDouble(handover.startMeasure.speed);
		holdIq[t] = handover.holdIq;
		phase[t] = loop.HandoverState();
		iq[t] = FocCheck::ToDouble(Foc::LoopAccess::template ConstDataOf<CurrentTag>(loop).iqReference);
		frequency[t] = static_cast<double>(static_cast<int32>(open.increment)) / 4294967296.0 * sampleRate;
	}

	char label[160];
	std::snprintf(label, sizeof label, "%s the open loop's start angle is the one the handover reads, in every tick", name);
	FocCheck::Report(label, static_cast<double>(orderErrors), 0.0, __LINE__);

	// The join tick: the first tick in the joining phase, and the first window whose start speed reaches the handover speed.
	int join = -1;
	int firstWindow = -1;
	const double threshold = FocCheck::ToDouble(Foc::LoopAccess::template ConstDataOf<Foc::Tag::Handover>(loop).startThreshold);
	for (int t = 0; t < steps; t++) {
		if (join < 0 && phase[t] == Foc::HandoverPhase::joining) {
			join = t;
		}
		if (firstWindow < 0 && direction * startSpeed[t] >= threshold) {
			firstWindow = t;
		}
	}
	// The threshold is the handover speed in a window, less the margin of the number type (StartMargin): 20 turns per second over 20 ticks
	// of 1/20000 s is 0.02 turn; the margin is 2q + 20 2^-33 with q the grid of the angle (2^-24 for a float, 2^-24 for IQ24, 0 for double).
	const double quantum = std::is_same_v<T, double> ? 0.0 : std::pow(2.0, -24.0);
	// The threshold is stored in T: an IQ24 rounds it to its grid, half an LSB (2^-25) off, and a float to about 1e-9 at 0.02.
	const double storage = std::is_same_v<T, double> ? 1e-12 : (IQType<T> ? std::pow(2.0, -25.0) + std::pow(2.0, -29.0) : 1e-8);
	std::snprintf(label, sizeof label, "%s the threshold is the handover speed in a window less the margin", name);
	FocCheck::Report(label, std::fabs(threshold - (0.02 - 2.0 * quantum - 20.0 * std::pow(2.0, -33.0))), storage, __LINE__);
	std::printf("%s: join at tick %d, first window at %d\n", name, join, firstWindow);
	FocCheck::Expect(join >= 0, name, __LINE__);
	if (join < 0) {
		return;
	}

	// (D) The rule's count: the join comes agreeTicks ticks after the first window at the handover speed.
	std::snprintf(label, sizeof label, "%s the join is agreeTicks after the first window at the handover speed", name);
	FocCheck::Expect(join == firstWindow + 5 - 1, label, __LINE__);
	std::snprintf(label, sizeof label, "%s the loop is joining before it is running", name);
	FocCheck::Expect(phase[join - 1] == Foc::HandoverPhase::starting && phase[join + joinTicksCount - 1] == Foc::HandoverPhase::running,
		label, __LINE__);

	// (B) The joined angle at the join equals the start angle; the offset is a quarter turn.
	double offset = WrappedDifference(start[join], run[join]);
	std::snprintf(label, sizeof label, "%s the joined angle at the join is the start angle (offset %.4f turn)", name, offset);
	FocCheck::Report(label, FocCheck::CircularError(joined[join], start[join]), StepBound<T>(), __LINE__);

	// (B) The joined angle's step falls by offset / joinTicks in each joining tick, and is the run's step after the join.
	double maxJoinStep = 0.0;
	for (int t = join + 1; t <= join + joinTicksCount; t++) {
		double expected = WrappedDifference(run[t], run[t - 1]) - offset / static_cast<double>(joinTicksCount);
		double actual = WrappedDifference(joined[t], joined[t - 1]);
		maxJoinStep = std::fmax(maxJoinStep, std::fabs(actual - expected));
	}
	std::snprintf(label, sizeof label, "%s the joined step is the run step less offset / joinTicks", name);
	FocCheck::Report(label, maxJoinStep, StepBound<T>(), __LINE__);

	// (B) The joined angle is the run angle once the join has run out.
	std::snprintf(label, sizeof label, "%s the joined angle after the join is the run angle", name);
	FocCheck::Report(label, FocCheck::CircularError(joined[join + joinTicksCount], run[join + joinTicksCount]), StepBound<T>(), __LINE__);

	// (B) The measured angle's steps and the decoupling's steps equal the run's steps in every tick, across the switch.
	double maxMeasuredStep = 0.0;
	double maxPreviousStep = 0.0;
	for (int t = 1; t < steps; t++) {
		double runStep = WrappedDifference(run[t], run[t - 1]);
		maxMeasuredStep = std::fmax(maxMeasuredStep, std::fabs(WrappedDifference(measured[t], measured[t - 1]) - runStep));
		if (t >= 2) {
			maxPreviousStep = std::fmax(maxPreviousStep, std::fabs(WrappedDifference(previous[t], previous[t - 1]) - runStep));
		}
	}
	std::snprintf(label, sizeof label, "%s the measured angle's steps are the run's steps, across the switch", name);
	FocCheck::Report(label, maxMeasuredStep, DiffBound<T>(), __LINE__);
	std::snprintf(label, sizeof label, "%s the decoupling's angle steps are the run's steps, across the switch", name);
	FocCheck::Report(label, maxPreviousStep, DiffBound<T>(), __LINE__);

	// (B) The speed of each period is the sum of the run's steps over it: periods that end after the first are checked.
	double maxSpeedError = 0.0;
	for (int t = speedRatio; t < steps; t += speedRatio) {
		double expected = 0.0;
		for (int s = t - static_cast<int>(speedRatio) + 1; s <= t; s++) {
			expected += WrappedDifference(run[s], run[s - 1]);
		}
		maxSpeedError = std::fmax(maxSpeedError, std::fabs(speed[t] - expected));
	}
	std::snprintf(label, sizeof label, "%s the period speeds are the run's speeds, across the join", name);
	FocCheck::Report(label, maxSpeedError, SpeedBound<T>(), __LINE__);

	// (C) The start is held at the start current, and the first release has the iq of the held value, with the speed loop taking over.
	int release = -1;
	for (int t = 1; t < steps; t++) {
		if (holdIq[t - 1] && !holdIq[t]) {
			release = t;
			break;
		}
	}
	// The release is at the first speed period end after the join starts: the periods end every speedRatio ticks from the first tick.
	const int expectedRelease = (join + static_cast<int>(speedRatio) - 1) / static_cast<int>(speedRatio) * static_cast<int>(speedRatio);
	std::snprintf(label, sizeof label, "%s the speed loop is released at the first speed period end after the join starts (tick %d)", name, expectedRelease);
	FocCheck::Expect(release == expectedRelease, label, __LINE__);

	// (A) The ramp: after the n-th starting tick the frequency is n acceleration / sampleRate, up to the handover speed, signed by the direction.
	double maxRampError = 0.0;
	for (int t = 0; t < join; t++) {
		const double expected = direction * std::fmin(static_cast<double>(t + 1) * 400.0 / sampleRate, 20.0);
		maxRampError = std::fmax(maxRampError, std::fabs(frequency[t] - expected));
	}
	std::snprintf(label, sizeof label, "%s the open loop's frequency follows the acceleration until the handover speed", name);
	FocCheck::Report(label, maxRampError, RampBound<T>(), __LINE__);
	if (release >= join) {
		std::snprintf(label, sizeof label, "%s the iq at the release is the held start current", name);
		FocCheck::Report(label, std::fabs(iq[release] - direction * 0.2), 1e-6, __LINE__);
	}
	std::snprintf(label, sizeof label, "%s the iq is the held start current while the speed loop holds it", name);
	double maxHeldError = 0.0;
	for (int t = 0; t < join; t++) {
		maxHeldError = std::fmax(maxHeldError, std::fabs(iq[t] - direction * 0.2));
	}
	FocCheck::Report(label, maxHeldError, 1e-6, __LINE__);
}


template<typename T, typename Loop>
void ExpectIdle(const char* name, Loop& loop);


// (E) A stationary run source: the rule never holds, the loop fails at its timeout, stops, and restores the user's references.
template<typename T>
void TimeoutChecks(const char* name) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.2f).Integral(0.5f).Tracking().FixedRate(500);
	}>;
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.template SpeedLoop<PidController>(speedRatio)
			.SinePwm();
	}>;
	using CurrentTag = typename Drive::Config::template Found<Foc::Tag::CurrentLoop>;

	Drive loop;
	loop.SetCurrentReference(FocCheck::FromDouble<T>(0.1), FocCheck::FromDouble<T>(0.05));
	loop.StartHandover(FocCheck::FromDouble<T>(20.0));
	const T stationary = FocCheck::FromDouble<T>(0.3);
	int failedAt = -1;
	for (int t = 0; t < 4000 && failedAt < 0; t++) {
		loop.SetMechanicalAngle(stationary).SetPhaseCurrents(T(0), T(0)).Resolve();
		if (loop.HandoverState() == Foc::HandoverPhase::failed) {
			failedAt = t;
		}
	}
	char label[160];
	std::snprintf(label, sizeof label, "%s the rule fails at the timeout (tick %d)", name, failedAt);
	FocCheck::Expect(failedAt == 3000 - 1, label, __LINE__);

	// The failure tick restores the user's references, and the next tick is the zero vector of a stopped loop.
	std::snprintf(label, sizeof label, "%s the user's references are restored at the failure", name);
	FocCheck::Report(label, std::fabs(FocCheck::ToDouble(Foc::LoopAccess::template ConstDataOf<CurrentTag>(loop).iqReference) - 0.05)
		+ std::fabs(FocCheck::ToDouble(Foc::LoopAccess::template ConstDataOf<CurrentTag>(loop).idReference) - 0.1), 1e-6, __LINE__);
	loop.SetMechanicalAngle(stationary).SetPhaseCurrents(T(0), T(0)).Resolve();
	std::snprintf(label, sizeof label, "%s a failed loop stops: the duties are 0.5", name);
	FocCheck::Expect(loop.Get().duty[0] == T(0.5) && loop.Get().duty[1] == T(0.5) && loop.Get().duty[2] == T(0.5), label, __LINE__);

	// (E) The loop is stopped by the failure: StartHandover is refused until Start, and is then accepted (see StoppedStartChecks).
	std::snprintf(label, sizeof label, "%s StartHandover is refused as notReady while the failed loop is stopped", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::notReady, label, __LINE__);
	loop.Start();
	std::snprintf(label, sizeof label, "%s StartHandover is accepted after a failure and Start", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::ok, label, __LINE__);
	loop.Stop();
	loop.Start();
	loop.SetMechanicalAngle(stationary).SetPhaseCurrents(T(0), T(0)).Resolve();
	ExpectIdle<T>(name, loop);

	// (G) Reset puts the procedure back to not started, with zero references.
	loop.Reset();
	loop.SetMechanicalAngle(stationary).SetPhaseCurrents(T(0), T(0)).Resolve();
	const Foc::Tag::Handover::Data<T, typename Drive::Config>& handover = Foc::LoopAccess::template ConstDataOf<Foc::Tag::Handover>(loop);
	std::snprintf(label, sizeof label, "%s Reset leaves the procedure not started, with the idle holds", name);
	FocCheck::Expect(!handover.started && handover.holdId && handover.holdIq, label, __LINE__);
	ExpectIdle<T>(name, loop);
}


// (F) The refusals of StartHandover, and that a refusal leaves the procedure as it was.
template<typename T>
void RefusalChecks(const char* name) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.2f).Integral(0.5f).Tracking().FixedRate(500);
	}>;
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.template SpeedLoop<PidController>(speedRatio)
			.SinePwm();
	}>;

	Drive loop;
	char label[160];
	const double nan = std::numeric_limits<double>::quiet_NaN();
	// A float holds NaN, which is refused as invalidParameter. An IQ holds none: the conversion of NaN gives the raw value zero, which the
	// zero refusal takes, so the check is the same refusal for the IQ.
	std::snprintf(label, sizeof label, "%s StartHandover refuses NaN with invalidParameter", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(nan)) == ResultStatus::invalidParameter, label, __LINE__);
	std::snprintf(label, sizeof label, "%s StartHandover refuses zero with invalidParameter", name);
	FocCheck::Expect(loop.StartHandover(T(0)) == ResultStatus::invalidParameter, label, __LINE__);
	// An IQ24 holds at most 128 turns per second, which is below half a turn per tick at 20 kHz (10000 turns per second), so its
	// outOfRange refusal is not reachable with the argument of the type: only the float takes the 1e6 check.
	if constexpr (!IQType<T>) {
		std::snprintf(label, sizeof label, "%s StartHandover refuses 1e6 turns per second with outOfRange", name);
		FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(1.0e6)) == ResultStatus::outOfRange, label, __LINE__);
	}
	std::snprintf(label, sizeof label, "%s a refused StartHandover leaves the procedure not started", name);
	const Foc::Tag::Handover::Data<T, typename Drive::Config>& handover = Foc::LoopAccess::template ConstDataOf<Foc::Tag::Handover>(loop);
	FocCheck::Expect(!handover.started && loop.HandoverState() == Foc::HandoverPhase::idle, label, __LINE__);
	std::snprintf(label, sizeof label, "%s a negative StartHandover is accepted", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(-20.0)) == ResultStatus::ok && handover.reversed, label, __LINE__);
}


// Compile-fail snippets (CompileFail/Handover*.cpp): one source (OpenLoop alone), two run sources without a start source, VoltageMode,
// a velocity-form speed PI, a speed PI without tracking, and Alignment. Two start sources are not a snippet: OpenLoop given twice is
// refused by the builder ("FOC: OpenLoop is given twice"), so the loop cannot hold two start sources.
// (H) Without a speed loop: the iq and the id the user set are restored at the join.
template<typename T>
void NoSpeedLoopChecks(const char* name) {
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.SinePwm();
	}>;
	using CurrentTag = typename Drive::Config::template Found<Foc::Tag::CurrentLoop>;

	Drive loop;
	loop.SetCurrentReference(FocCheck::FromDouble<T>(0.1), FocCheck::FromDouble<T>(0.05));
	loop.StartHandover(FocCheck::FromDouble<T>(20.0));
	char label[160];
	bool heldWhileStarting = true;
	int join = -1;
	for (int t = 0; t < 2000; t++) {
		T startT = T(0);
		T runT = RunAngleOf<T>(loop, startT);
		loop.SetMechanicalAngle(runT).SetPhaseCurrents(T(0), T(0)).Resolve();
		if (loop.HandoverState() == Foc::HandoverPhase::starting) {
			const typename CurrentTag::template Data<T, typename Drive::Config>& current =
				Foc::LoopAccess::template ConstDataOf<CurrentTag>(loop);
			heldWhileStarting = heldWhileStarting && FocCheck::ToDouble(current.idReference) == 0.0
				&& std::fabs(FocCheck::ToDouble(current.iqReference) - 0.2) <= 1e-6;
		} else if (join < 0) {
			join = t;
		}
	}
	std::snprintf(label, sizeof label, "%s the references are held at the start current while starting", name);
	FocCheck::Expect(heldWhileStarting && join >= 0, label, __LINE__);
	const typename CurrentTag::template Data<T, typename Drive::Config>& current = Foc::LoopAccess::template ConstDataOf<CurrentTag>(loop);
	std::snprintf(label, sizeof label, "%s the user's references are restored after the join", name);
	FocCheck::Report(label, std::fabs(FocCheck::ToDouble(current.iqReference) - 0.05)
		+ std::fabs(FocCheck::ToDouble(current.idReference) - 0.1), 1e-6, __LINE__);
}


// The idle phase: the handover holds the current references at zero, so the loop makes no torque, and the joined angle is the start source's.
template<typename T, typename Loop>
void ExpectIdle(const char* name, Loop& loop) {
	using CurrentTag = typename Loop::Config::template Found<Foc::Tag::CurrentLoop>;
	const typename CurrentTag::template Data<T, typename Loop::Config>& current = Foc::LoopAccess::template ConstDataOf<CurrentTag>(loop);
	char label[160];
	std::snprintf(label, sizeof label, "%s the handover is idle, with zero current references", name);
	FocCheck::Expect(loop.HandoverState() == Foc::HandoverPhase::idle && current.idReference == T(0) && current.iqReference == T(0), label, __LINE__);
}


// The phases: StartHandover is accepted when idle and refused as busy in starting, joining and running; Stop and Start go to idle.
template<typename T>
void PhaseChecks(const char* name) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.2f).Integral(0.5f).Tracking().FixedRate(500);
	}>;
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.template SpeedLoop<PidController>(speedRatio)
			.SinePwm();
	}>;

	Drive loop;
	char label[160];
	ExpectIdle<T>(name, loop);
	loop.SetCurrentReference(FocCheck::FromDouble<T>(0.1), FocCheck::FromDouble<T>(0.05));
	loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	ExpectIdle<T>(name, loop);

	std::snprintf(label, sizeof label, "%s StartHandover is accepted when idle", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::ok, label, __LINE__);
	std::snprintf(label, sizeof label, "%s StartHandover is refused as busy while starting", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::busy, label, __LINE__);

	int tick = 0;
	while (loop.HandoverState() == Foc::HandoverPhase::starting && tick < 5000) {
		T start = T(0);
		T run = RunAngleOf<T>(loop, start);
		loop.SetMechanicalAngle(run).SetPhaseCurrents(T(0), T(0)).Resolve();
		tick++;
	}
	std::snprintf(label, sizeof label, "%s the join is reached", name);
	FocCheck::Expect(loop.HandoverState() == Foc::HandoverPhase::joining, label, __LINE__);
	std::snprintf(label, sizeof label, "%s StartHandover is refused as busy while joining", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::busy, label, __LINE__);

	while (loop.HandoverState() == Foc::HandoverPhase::joining && tick < 5000) {
		T start = T(0);
		T run = RunAngleOf<T>(loop, start);
		loop.SetMechanicalAngle(run).SetPhaseCurrents(T(0), T(0)).Resolve();
		tick++;
	}
	std::snprintf(label, sizeof label, "%s the run is reached", name);
	FocCheck::Expect(loop.HandoverState() == Foc::HandoverPhase::running, label, __LINE__);
	std::snprintf(label, sizeof label, "%s StartHandover is refused as busy while running", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::busy, label, __LINE__);

	loop.Stop();
	loop.Start();
	loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	ExpectIdle<T>(name, loop);
	std::snprintf(label, sizeof label, "%s StartHandover is accepted again after Start", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::ok, label, __LINE__);
}


// A non-finite tick between the windows: the speed windows are primed again, and the rule's count is cleared, so no speed from before the
// gap completes the rule. The gap is at tick 1022, after three agreeing ticks of the window that ends at 1020; with the windows primed the
// next window ends at 1043, and the join comes at the fifth agreeing tick, 1047. Float and double only: an IQ holds no NaN, so no
// angle of it is non-finite.
template<typename T>
void HaltGapChecks(const char* name) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.2f).Integral(0.5f).Tracking().FixedRate(500);
	}>;
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.template SpeedLoop<PidController>(speedRatio)
			.SinePwm();
	}>;

	Drive loop;
	loop.StartHandover(FocCheck::FromDouble<T>(20.0));
	const int gap = 1022;
	int join = -1;
	for (int t = 0; t < 1500 && join < 0; t++) {
		T start = T(0);
		T run = RunAngleOf<T>(loop, start);
		if (t == gap) {
			run = FocCheck::FromDouble<T>(std::numeric_limits<double>::quiet_NaN());
		}
		loop.SetMechanicalAngle(run).SetPhaseCurrents(T(0), T(0)).Resolve();
		if (loop.HandoverState() == Foc::HandoverPhase::joining) {
			join = t;
		}
	}
	char label[160];
	std::snprintf(label, sizeof label, "%s after a non-finite gap the join comes 25 ticks later (tick %d)", name, join);
	FocCheck::Expect(join == 1047, label, __LINE__);
}


// A zero offset on the run source stays allowed with a handover: the zero is the absolute sensor's, and the loop steps with it.
template<typename T>
void ZeroChecks(const char* name) {
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Zero(0.25f)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.SinePwm();
	}>;

	Drive loop;
	loop.StartHandover(FocCheck::FromDouble<T>(20.0));
	for (int t = 0; t < 10; t++) {
		loop.SetMechanicalAngle(FocCheck::FromDouble<T>(0.5)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	char label[160];
	std::snprintf(label, sizeof label, "%s a zero offset builds with the run source and the loop steps", name);
	FocCheck::Expect(loop.HandoverState() == Foc::HandoverPhase::starting, label, __LINE__);
}


// The run source's readiness: a SensorlessSmo run source is ready when its observer's IsConverged is true, and the rule reads that.
template<typename T>
void SensorlessReadinessChecks(const char* name) {
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(10000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(10000)
			.SensorlessSmo(Foc::SmoConfig{
				.sampleRate = 10000.0,
				.voltageBase = 24.0,
				.currentBase = 10.0,
				.resistance = 0.515,
				.inductance = 0.286e-3,
				.slidingGain = 0.5,
				.filterGain = 0.1,
				.errorLimit = 0.5,
				.fluxLinkage = 2.41e-3,
				.convergedFraction = 0.5,
				.speedRatio = 40,
				.topElectricalSpeed = 200.0,
				.minElectricalSpeed = 10.0
			})
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.SinePwm();
	}>;
	using Chain = typename Drive::Config;

	Drive loop;
	Foc::Tag::SensorlessSmo::Data<T, Chain>& sensorless = Foc::LoopAccess::template DataOf<Foc::Tag::SensorlessSmo>(loop);
	char label[160];
	sensorless.estimator.convergedTicks = 0;
	std::snprintf(label, sizeof label, "%s the run source is not ready while the observer has not converged", name);
	FocCheck::Expect(!Foc::Tag::Handover::RunReady<Chain>(loop), label, __LINE__);
	sensorless.estimator.convergedTicks = sensorless.estimator.speedRatio;
	std::snprintf(label, sizeof label, "%s the run source is ready once the observer has converged", name);
	FocCheck::Expect(Foc::Tag::Handover::RunReady<Chain>(loop) && loop.IsConverged(), label, __LINE__);
}


}


// (I) A stopped loop refuses StartHandover with notReady: a request made while the loop is stopped would be lost at the next Start (Start
// restarts the procedure from idle). After a failure the loop is stopped, so the refusal holds there too; Start then accepts the request.
template<typename T>
void StoppedStartChecks(const char* name) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.2f).Integral(0.5f).Tracking().FixedRate(500);
	}>;
	using Current = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.5f).FixedRate(20000);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>()
			.OpenLoop(20000)
			.AbsoluteSensor(1)
			.Handover(HandoverTestConfig())
			.CurrentSense()
			.template CurrentLoop<Current, Current>()
			.template SpeedLoop<PidController>(speedRatio)
			.SinePwm();
	}>;

	char label[200];
	Drive fresh;
	fresh.Stop();
	std::snprintf(label, sizeof label, "%s a stopped idle loop refuses StartHandover with notReady", name);
	FocCheck::Expect(fresh.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::notReady
		&& fresh.HandoverState() == Foc::HandoverPhase::idle, label, __LINE__);
	fresh.Start();
	std::snprintf(label, sizeof label, "%s StartHandover is accepted once the loop is started again", name);
	FocCheck::Expect(fresh.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::ok, label, __LINE__);

	Drive loop;
	loop.StartHandover(FocCheck::FromDouble<T>(20.0));
	const T stationary = FocCheck::FromDouble<T>(0.3);
	int failedAt = -1;
	for (int t = 0; t < 4000 && failedAt < 0; t++) {
		loop.SetMechanicalAngle(stationary).SetPhaseCurrents(T(0), T(0)).Resolve();
		if (loop.HandoverState() == Foc::HandoverPhase::failed) {
			failedAt = t;
		}
	}
	std::snprintf(label, sizeof label, "%s the rule fails at the timeout before the stopped-loop checks (tick %d)", name, failedAt);
	FocCheck::Expect(failedAt == 3000 - 1, label, __LINE__);
	std::snprintf(label, sizeof label, "%s a failed, stopped loop refuses StartHandover with notReady and stays failed", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::notReady
		&& loop.HandoverState() == Foc::HandoverPhase::failed, label, __LINE__);
	loop.Start();
	std::snprintf(label, sizeof label, "%s after Start a failed loop accepts StartHandover, and the request is not lost", name);
	FocCheck::Expect(loop.StartHandover(FocCheck::FromDouble<T>(20.0)) == ResultStatus::ok, label, __LINE__);
	loop.SetMechanicalAngle(stationary).SetPhaseCurrents(T(0), T(0)).Resolve();
	std::snprintf(label, sizeof label, "%s the accepted request is the procedure's first tick (starting)", name);
	FocCheck::Expect(loop.HandoverState() == Foc::HandoverPhase::starting, label, __LINE__);
}


int main() {
	StoppedStartChecks<float>("float");
	StoppedStartChecks<IQ<24, 64>>("IQ24");
	JoinChecks<float>("float, forward", 1.0);
	JoinChecks<double>("double, forward", 1.0);
	JoinChecks<IQ<24, 64>>("IQ24, forward", 1.0);
	JoinChecks<float>("float, reversed", -1.0);
	JoinChecks<IQ<24, 64>>("IQ24, reversed", -1.0);
	TimeoutChecks<float>("float");
	TimeoutChecks<double>("double");
	TimeoutChecks<IQ<24, 64>>("IQ24");
	RefusalChecks<float>("float");
	RefusalChecks<IQ<24, 64>>("IQ24");
	NoSpeedLoopChecks<float>("float");
	NoSpeedLoopChecks<IQ<24, 64>>("IQ24");
	PhaseChecks<float>("float");
	PhaseChecks<IQ<24, 64>>("IQ24");
	HaltGapChecks<float>("float");
	HaltGapChecks<double>("double");
	ZeroChecks<float>("float");
	ZeroChecks<IQ<24, 64>>("IQ24");
	SensorlessReadinessChecks<float>("float");
	SensorlessReadinessChecks<IQ<24, 64>>("IQ24");
	return FocCheck::Finish();
}
