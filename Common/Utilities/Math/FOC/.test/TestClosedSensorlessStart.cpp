#include "ClosedLoopHarness.h"
#include "ClosedLoopModel.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/FOC/Modules/Angle/SensorlessSmo.h>
#include <Utilities/Math/FOC/Modules/Angle/Handover.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <numbers>
#include <type_traits>
#include <vector>


// Closed-loop checks of the sensorless start on the maxon plant of the harness: the sense of the phase currents, then the start itself, an
// open-loop start with the current held at the start value, the handover to the observer, the join, and the speed loop with a load step.
// The plant, the sensor error and the stationary hold are those of ClosedLoopHarness.h. The observer's build values are the transfer of
// TestClosedSensorless.cpp, with the minimum speed of 20 turns per second and the top speed of 1000 turns per second.
//
// The loop has no Decoupling. Decoupling takes the per-tick difference of the loop's angle; with a sensorless source that is the observer's
// angle, and its per-tick error enters the decoupling voltage. Bounding that error through the speed loop's closed-loop gain (the speed
// error from the angle error, and back into the observer's compensation) gives a loop gain of about 2.1 to 2.4 with the bounds of this file,
// so no fixed point exists for the bound. A decoupling taken from the observer's held speed, and a closed-loop bound for the start, are not
// derived here: the limit is stated, and both are open.
// The start runs without the decoupling, and the model of the loop has no decoupling term (its d voltage carries the missing cross term as
// a bounded disturbance, ComputeSizes).
//
// (S) The sense. The plant's phase sensor has an offset of 0.3 A on phase A, -0.2 A on phase B and a gain error of 5 %, so the measured
// current is 1.05 i + offset. The loop's CurrentSense is calibrated to that (the offsets in per unit of CurrentBase, the gain 1 / 1.05 on
// each phase). A current loop on the stationary hold, with iq at 0.1 per unit, is compared each tick with the plant's stationary currents
// before the tick. The sensor latches at the end of each tick, so the first tick (the unlatched zero) is not compared. Bound: each value is one
// rounding of a value of at most 0.5 per unit, the offset subtraction, the gain (one rounding), and the Clarke transform (one product and one
// sum): about 8 roundings, 8 u 0.5 = 2.4e-7 for a float (u = 2^-24, bound 3e-7), 8 half-LSB roundings of 2^-25 = 2.4e-7 for IQ<24, 64>
// (bound 4e-7), and 1e-12 for a double. The uncalibrated loop reads its alpha with the offset of phase A (0.03 per unit): its error must
// exceed 0.01 per unit. The inverter's limit under the stationary hold is checked in TestClosedHoldLimit.cpp.
//
// (P) The start. From rest, with the load torque of 0.005 N m (the start load) through the start:
// - StartHandover(40 turns per second) at tick 0: the open loop's frequency ramps at 200 turns per second squared (0.2 s, 4000 ticks); the
//   start current is held at 0.05 per unit (0.5 A): the torque Kt iq = 0.0145 N m, 2.9 times the load. The rotor's load angle cos d = L / (Kt iq)
//   is 0.34 at hold (d = 70 deg), and during the ramp the torque must also give J alpha = 1.35e-5 * 200 2 pi / 8 = 2.1e-3 N m: cos d = 0.49
//   (d = 61 deg), short of the 90 deg pull-out.
// - The rule: the start speed at least 40 turns per second, the observer's speed within 4 turns per second of it, and the observer converged,
//   for 40 consecutive ticks (two speed windows of 40 ticks). The join runs 400 ticks (20 ms). The timeout is 8000 ticks (0.4 s).
// - The speed loop (the harness's positional PI with Integral and Tracking) at a reference of 60 rad/s mechanical (76.4 turns per second
//   electrical) from the join. The load torque steps from 0.005 to 0.02 N m at tick 8000 and returns at tick 12000. The run is 16000 ticks.
// The observer's floor of 20 turns per second is half the handover speed. The boundary layer: the margin E0 |den| / (|c| G |Q - 1 + K| E) is
// above 1 at the handover speed and at the reference (BoundaryMargin, the form of TestClosedSensorless.cpp).
//
// Checks, each derived before the run or printed without a bound (the kind is in its line):
// - Phases starting, joining, running, each entered once, the join within the timeout. Derived: the phase order of the handover.
// - Starting: the id reference is zero and the iq reference is the start current, within 1e-6 per unit (one rounding into T).
// - The open-loop frequency is min(n a / fs, handover speed) after the n-th starting tick: bound 1e-2 turn per second for float and IQ
//   (4000 float additions, each at most half an ulp of 2^-33 per tick, times 20000: 9.3e-3), 3e-6 for double.
// - The join: the joined angle is the start angle at the join, and its step per tick is the run step less offset / joinTicks, bound 4e-7 turn
//   for float and IQ (two angle roundings of 2e-7), 1e-12 for double.
// - The reference reached within 2 % of the reference in 0.2 s after the join: a stated envelope (the speed loop's own response is not
//   derived here: the closed-loop bound is not derived).
// - No limit of the PI outputs, PI integrators, modulator radius or inverter acts from the join on (the harness detectors).
// - The boundary-layer margin at the handover speed and at the reference, above 1 (derived, BoundaryMargin).
// - The weak start (0.005 per unit, which cannot drag the rotor under the load): it fails at its timeout, never joins, and the loop is
//   stopped after the failure (every duty the zero vector).
// - The model's linearity: the load response of the model from the state at the first running tick equals the response from zero state, to
//   1e-9 rad/s (the double rounding of the model over the run). This shows the model's load response does not depend on the start state, which
//   the load-step print below relies on.
//
// The observer's angle after the join (check A) is a per-tick invariant, not a derived bound on the closed loop. Its formula is the
// constant-speed form of the observer (SensorlessSmo.h) evaluated on the plant's own speed trajectory: the compensated angle lags the
// electrical angle by the observer's transfer at the speed the retune holds, and the invariant is
//   B(k) = B0 + S (|held(k) - w(k)| + R(k)),
// where B0 is the table's interpolation bound plus the plant's RK4 term (1e-6 turn, derived in TestClosedSensorless.cpp's header, lines 13
// to 31, at 2400 rad/s, above the run's speeds) plus the number type's term (float 3e-7, IQ24 2.2e-6, double 1e-12, the same header; the IQ24
// value takes the IQ atan2's error from IQAtan2.h, which measures it by a sweep); S is the supremum of |d lag / dw| over [0, top] in turns per
// turn per tick (SlopeBound); held(k) is the observer's speed held after tick k, in turns per tick; w(k) is the plant's electrical speed
// before tick k, in turns per tick; R(k) is the range of the plant's speed over the last speed window.
// The formula covers the held speed's lag behind the true speed (the first term) and the change of the true speed over the window (R). It
// does not cover the observer's own transient under a speed change beyond that window range, nor the effect of the angle error on the speed
// loop. Its values are those the run and the plant produce, so the check is an invariant of the trajectory the loop produced. Its largest
// ratio of error to bound is 0.92, at the first running tick (the first tick after the join, where the speed loop takes its first steps);
// that is not a margin on the closed loop.
// The steady states (check B) are per-tick invariants too. Each steady window starts after the model's settling: the model (the state at the
// first running tick, with the run's load) comes within 2 % of the reference after its last sample outside that band. In a steady window the
// run's speed is within |model - reference| plus the model's speed bound for the neglected terms (the rounding, the d-axis cross term, and the
// angle error through the Park transform and the speed sum's per-period error). That bound takes the angle bound as the largest of check A's
// per-tick bounds over the run, a number from the run and not a fixed point. The angle is within check A's per-tick bound over the window.
// The constant-speed form B0 + S |held - w| is not used: the steady windows' speed range over a speed window is above B0 / S (the speed loop's
// period-to-period steps, printed).
// The load step (check C) is printed, not bounded: the difference of the two runs (with and without the load step, the same start) against
// the difference of the two model runs. A bound on that difference needs the closed-loop bound, which is not derived here.
//
// The changed parameters (in scratch copies of this file, never in the repository), each expected to fail check A or B: the compensation
// removed (the module's return of the observer's angle alone), the observer's Ls times 1.2 (the observer's config only), and the observer's
// Kslf not the table's (the observer's field only). A start current too low to drag the rotor is checked in this file: the weak start.
namespace {


constexpr double plantRate = 20000.0;
constexpr double offsetPhaseA = 0.3;
constexpr double offsetPhaseB = -0.2;
constexpr double gainError = 0.05;
constexpr int senseTicks = 1000;
constexpr double senseReference = 0.1;
constexpr double startLoad = 0.005;
constexpr double stepLoad = 0.02;
constexpr double startCurrent = 0.05;
constexpr double weakCurrent = 0.005;
constexpr double handoverTurns = 40.0;
constexpr double accelerationTurns = 200.0;
constexpr double speedReferenceMech = 60.0;
constexpr int runTicks = 16000;
constexpr int loadStepTick = 8000;
constexpr int loadReturnTick = 12000;
constexpr int joinTicksCount = 400;
constexpr int agreeTicksCount = 40;
constexpr int timeoutTicksCount = 8000;
constexpr int windowTicks = 40;
constexpr int reachTicks = 4000;
constexpr double reachBand = 0.02;
constexpr double plantPsi = Simulation::MaxonEc45Flat251601::FluxLinkage;
constexpr double plantRs = Simulation::MaxonEc45Flat251601::StatorResistance;
constexpr double plantLs = Simulation::MaxonEc45Flat251601::StatorInductance;
constexpr double plantInertia = Simulation::MaxonEc45Flat251601::RotorInertia;
constexpr double plantPolePairs = static_cast<double>(Simulation::MaxonEc45Flat251601::PolePairs);
constexpr double integrationTerm = 1e-6;
constexpr double linearityBound = 1e-9;


// The observer's build values: the transfer of TestClosedSensorless.cpp (Kslide 0.5, Kslf 0.25, E0 0.5), the top speed of 1000 turns per
// second and the minimum speed of 20 turns per second (the floor of IsConverged).
constexpr FOC::SmoConfig StartSmoConfig() {
	return FOC::SmoConfig{
		.sampleRate = plantRate,
		.voltageBase = 24.0,
		.currentBase = 10.0,
		.resistance = plantRs,
		.inductance = plantLs,
		.slidingGain = 0.5,
		.filterGain = 0.25,
		.errorLimit = 0.5,
		.fluxLinkage = plantPsi,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 1000.0,
		.minElectricalSpeed = 20.0
	};
}


// The handover of the start: the start current, the ramp, the handover speed and tolerance, the windows and the ticks (see the header).
constexpr FOC::HandoverConfig StartHandoverConfig() {
	return FOC::HandoverConfig{
		.startCurrent = startCurrent,
		.acceleration = accelerationTurns,
		.handoverSpeed = handoverTurns,
		.speedTolerance = 4.0,
		.measureRatio = windowTicks,
		.agreeTicks = agreeTicksCount,
		.joinTicks = joinTicksCount,
		.timeoutTicks = timeoutTicksCount
	};
}


// The same handover with the weak start current, which cannot drag the rotor under the load.
constexpr FOC::HandoverConfig WeakHandoverConfig() {
	FOC::HandoverConfig config = StartHandoverConfig();
	config.startCurrent = weakCurrent;
	return config;
}


template<typename T>
using StartSpeedPid = ClosedLoop::SpeedPid<T>;


template<typename T>
using StartCurrentPid = ClosedLoop::CurrentPid<T>;


// The loop of the start (without Decoupling, see the header), with the handover's configuration given as a function.
template<typename T, FOC::HandoverConfig (*Make)()>
using StartLoopOf = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>()
		.OpenLoop(20000)
		.SensorlessSmo(StartSmoConfig())
		.Handover(Make())
		.CurrentSense()
		.template CurrentLoop<StartCurrentPid<T>, StartCurrentPid<T>>()
		.template SpeedLoop<StartSpeedPid<T>>(ClosedLoop::speedRatio)
		.SinePwm();
}>;


template<typename T>
using SenseLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>()
		.AbsoluteSensor(ClosedLoop::polePairs)
		.CurrentSense()
		.template CurrentLoop<StartCurrentPid<T>, StartCurrentPid<T>>()
		.SinePwm();
}>;


// The bound of the number type's term of the compensation's error (TestClosedSensorless.cpp's header, lines 13 to 31; see the header here).
template<typename T>
constexpr double NumberTypeTerm() {
	if constexpr (IQType<T>) {
		return 2.2e-6;
	} else if constexpr (std::is_same_v<T, float>) {
		return 3e-7;
	} else {
		return 1e-12;
	}
}


// The largest error of a current loop's stationary currents against the plant's, over a run on the stationary hold (the first tick is the
// unlatched sensor and is not compared).
template<typename T>
double SenseError(bool calibrated) {
	ClosedLoop::Plant plant;
	ClosedLoop::SetSenseError(plant, offsetPhaseA, offsetPhaseB, gainError);
	SenseLoop<T> loop;
	if (calibrated) {
		ClosedLoop::CalibrateSense(loop, offsetPhaseA, offsetPhaseB, gainError);
	}
	loop.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(senseReference));

	using CurrentData = typename FOC::Tag::CurrentSense::template Data<T, typename SenseLoop<T>::Config>;
	double largest = 0.0;
	for (int tick = 0; tick < senseTicks; tick++) {
		const Simulation::Pmsm<double>& motor = plant.template Get<Simulation::Pmsm>();
		const double id = motor.CurrentD();
		const double iq = motor.CurrentQ();
		const double theta = motor.ThetaE();
		const double trueAlpha = (id * std::cos(theta) - iq * std::sin(theta)) / ClosedLoop::currentBase;
		const double trueBeta = (id * std::sin(theta) + iq * std::cos(theta)) / ClosedLoop::currentBase;

		ClosedLoop::Tick<ClosedLoop::VoltageHold::stationary>(plant, loop);

		const CurrentData& sense = FOC::LoopAccess::template ConstDataOf<FOC::Tag::CurrentSense>(loop);
		if (tick > 0) {
			largest = std::fmax(largest, std::fabs(FOCCheck::ToDouble(sense.alpha) - trueAlpha));
			largest = std::fmax(largest, std::fabs(FOCCheck::ToDouble(sense.beta) - trueBeta));
		}
	}
	return largest;
}


template<typename T>
void SenseChecks(const char* name, double bound) {
	const double calibrated = SenseError<T>(true);
	const double uncalibrated = SenseError<T>(false);

	char label[160];
	std::snprintf(label, sizeof label, "%s the calibrated sense reads the plant's stationary currents (largest %.3g per unit)", name,
		calibrated);
	FOCCheck::Report(label, calibrated, bound, __LINE__);
	std::snprintf(label, sizeof label, "%s the uncalibrated sense reads the sensor error (largest %.3g per unit)", name, uncalibrated);
	FOCCheck::Expect(uncalibrated > 0.01, label, __LINE__);
}


// The boundary-layer margin of a run at the turns per tick w and the back EMF emf (per unit of Vb): E0 |den| / (|c| G |Q - 1 + K| emf).
// The values are those of SensorlessSmo.h, in double, as TestClosedSensorless.cpp has them.
double BoundaryMargin(double w, double filterGain, double slidingGain, double errorLimit, double emf) {
	const double vb = 24.0;
	const double ib = 10.0;
	const double oneMinusF = -std::expm1(-plantRs * (1.0 / plantRate) / plantLs);
	const double f = 1.0 - oneMinusF;
	const double g = vb / ib / plantRs * oneMinusF;
	const double d = 2.0 * slidingGain;
	const std::complex<double> q = std::exp(std::complex<double>(0.0, 2.0 * std::numbers::pi * w));
	const double omega = 2.0 * std::numbers::pi * w * plantRate;
	const std::complex<double> factor = plantRs * (q - f) / (std::complex<double>(plantRs, omega * plantLs) * oneMinusF);
	const std::complex<double> denominator = (q - f) * (q - 1.0 + filterGain) + g * d * ((1.0 + filterGain) * q - (1.0 - filterGain));
	const double errorPerEmf = std::abs(factor) * g * std::abs(q - 1.0 + filterGain) / std::abs(denominator);
	return errorLimit / (errorPerEmf * emf);
}


// The supremum of |d lag / dw| over [0, top] in turns per turn per tick: the central difference of the table's exact lag on a grid of 1024
// points (the grid's step g), with the difference's step h = 1e-7 turn per tick. The difference's truncation is h^2 / 6 times the third
// derivative, below 1e-9 for the derivative's bound of the header (about 1e5 for this configuration); its rounding is 1e-16 times the lag over
// h, about 1e-10. Both are added as 1e-9. The supremum is the largest difference on the grid plus g / 2 times the table's sup |lag''|.
double SlopeBound(const FOC::SmoConfig& config, const FOC::SmoExactTable& exact) {
	const int grid = 1024;
	const double top = config.topElectricalSpeed / config.sampleRate;
	const double step = top / static_cast<double>(grid);
	const double h = 1.0e-7;
	double largest = 0.0;
	for (int index = 1; index <= grid; index++) {
		const double w = step * static_cast<double>(index);
		const double slope = (FOC::SmoExactTable::LagAt(config, w + h) - FOC::SmoExactTable::LagAt(config, w - h)) / (2.0 * h);
		largest = std::fmax(largest, std::fabs(slope));
	}
	return largest + step / 2.0 * exact.lagSecondBound + 1e-9;
}


// The record of a run, per tick: the phase after the tick, the angles (start, run and joined, turns), the truth before the tick (the angle and
// the speed in turns per tick), the held speed after the tick (turns per tick), the references, the frequency (turns per second), and the
// plant's mechanical speed after the tick (rad/s). The limits acted from the join on, and the join is the first joining tick.
struct StartRecord {
	std::vector<FOC::HandoverPhase> phase;
	std::vector<double> start;
	std::vector<double> run;
	std::vector<double> joined;
	std::vector<double> truthAngle;
	std::vector<double> truthRate;
	std::vector<double> held;
	std::vector<double> iq;
	std::vector<double> id;
	std::vector<double> frequency;
	std::vector<double> speed;
	ClosedLoop::LimitTally tally;
	int join = -1;
	int failed = -1;
	bool stopped = true;
	// The state the model starts from: the first tick in the running phase, read before that tick.
	ClosedLoop::QState state;
	bool hasState = false;
	int stateTick = -1;
};


// A memory of the run's electrical angle (turns, wrapped to one turn) as the unwrapped value nearest to the plant's electrical angle now.
double Unwrapped(double electricalNow, double wrapped) {
	return wrapped + std::floor(electricalNow - wrapped + 0.5);
}


// The model's state of the loop and the plant before a tick (ClosedLoop::QState), from the run.
template<typename T, typename Loop>
ClosedLoop::QState CaptureState(Loop& loop, ClosedLoop::Plant& plant) {
	using Chain = typename Loop::Config;
	using CurrentTag = typename Chain::template Found<FOC::Tag::CurrentLoop>;
	using SpeedTag = typename Chain::template Found<FOC::Tag::SpeedLoop>;
	const typename CurrentTag::template Data<T, Chain>& current = FOC::LoopAccess::template ConstDataOf<CurrentTag>(loop);
	const typename SpeedTag::template Data<T, Chain>& speed = FOC::LoopAccess::template ConstDataOf<SpeedTag>(loop);
	const FOC::LoopState<T>& loopState = FOC::LoopAccess::State(loop);
	const Simulation::Pmsm<double>& motor = plant.template Get<Simulation::Pmsm>();
	const Simulation::Rotor<double>& rotor = plant.template Get<Simulation::Rotor>();
	ClosedLoop::QState state;
	state.reference = FOCCheck::ToDouble(speed.reference);
	state.iq = motor.CurrentQ();
	state.omega = rotor.Speed();
	state.theta = rotor.ThetaM();
	state.voltage = FOCCheck::ToDouble(loopState.vq);
	state.currentIntegral = FOCCheck::ToDouble(current.iqController.GetIntegral());
	state.speedIntegral = FOCCheck::ToDouble(speed.controller.GetIntegral());
	state.iqReference = FOCCheck::ToDouble(current.iqReference);
	// The speed measure holds the MeasuredAngle: the run angle plus the join's offset. The model's angle is the plant's, so the memory is
	// unwrapped against the measured angle now, and the offset is removed.
	const typename FOC::Tag::Handover::template Data<T, Chain>& handover = FOC::LoopAccess::template ConstDataOf<FOC::Tag::Handover>(loop);
	const double offset = FOCCheck::ToDouble(handover.offset);
	const double measuredNow = plantPolePairs * rotor.ThetaM() / (2.0 * std::numbers::pi) + offset;
	state.speedAccumulated = FOCCheck::ToDouble(speed.measure.accumulated);
	state.speedPrevious = Unwrapped(measuredNow, FOCCheck::ToDouble(speed.measure.previous)) - offset;
	state.speedPrimed = speed.measure.primed;
	state.counter = speed.measure.counter;
	// The loop has no Decoupling: the current loop keeps no angle memory, and the model has no turns term.
	state.decoupled = false;
	return state;
}


// The run of the start for the number type T and the handover configuration Make, for the given ticks. The load steps only when withLoad.
template<typename T, FOC::HandoverConfig (*Make)()>
StartRecord Simulate(int ticks, bool withLoad) {
	using Loop = StartLoopOf<T, Make>;
	using Chain = typename Loop::Config;
	using CurrentTag = typename Chain::template Found<FOC::Tag::CurrentLoop>;

	ClosedLoop::Plant plant;
	ClosedLoop::SetSenseError(plant, offsetPhaseA, offsetPhaseB, gainError);
	Loop loop;
	ClosedLoop::CalibrateSense(loop, offsetPhaseA, offsetPhaseB, gainError);
	loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(speedReferenceMech));
	plant.template Get<Simulation::ConstantLoad>().SetTorque(startLoad);
	loop.StartHandover(FOCCheck::FromDouble<T>(handoverTurns));

	StartRecord record;
	for (int tick = 0; tick < ticks; tick++) {
		const Simulation::Pmsm<double>& motor = plant.template Get<Simulation::Pmsm>();
		const Simulation::Rotor<double>& rotor = plant.template Get<Simulation::Rotor>();
		double angle = motor.ThetaE() / (2.0 * std::numbers::pi);
		angle -= std::floor(angle);
		record.truthAngle.push_back(angle);
		record.truthRate.push_back(rotor.Speed() * plantPolePairs / (2.0 * std::numbers::pi) / plantRate);

		if (withLoad && tick == loadStepTick) {
			plant.template Get<Simulation::ConstantLoad>().SetTorque(stepLoad);
		}
		if (withLoad && tick == loadReturnTick) {
			plant.template Get<Simulation::ConstantLoad>().SetTorque(startLoad);
		}
		if (!record.hasState && loop.HandoverState() == FOC::HandoverPhase::running) {
			record.state = CaptureState<T>(loop, plant);
			record.hasState = true;
			record.stateTick = tick;
		}
		const ClosedLoop::LimitActs acts = ClosedLoop::TickSensed<ClosedLoop::VoltageHold::stationary>(plant, loop);

		const FOC::HandoverPhase phase = loop.HandoverState();
		record.phase.push_back(phase);
		if (phase == FOC::HandoverPhase::joining && record.join < 0) {
			record.join = tick;
		}
		if (record.join >= 0) {
			record.tally.Add(acts);
		}
		if (phase == FOC::HandoverPhase::failed && record.failed < 0) {
			record.failed = tick;
		} else if (record.failed >= 0 && tick > record.failed) {
			// After the failure the loop is stopped: every duty is the zero vector.
			const typename Loop::Out out = loop.Get();
			record.stopped = record.stopped && out.duty[0] == T(0.5) && out.duty[1] == T(0.5) && out.duty[2] == T(0.5);
		}
		const FOC::Tag::OpenLoop::Data<T, Chain>& open = FOC::LoopAccess::template ConstDataOf<FOC::Tag::OpenLoop>(loop);
		const FOC::Tag::SensorlessSmo::Data<T, Chain>& sensorless = FOC::LoopAccess::template ConstDataOf<FOC::Tag::SensorlessSmo>(loop);
		const typename CurrentTag::template Data<T, Chain>& current = FOC::LoopAccess::template ConstDataOf<CurrentTag>(loop);
		record.start.push_back(FOCCheck::ToDouble(FOC::Tag::OpenLoop::Turns<T>(open.phase)));
		record.run.push_back(FOCCheck::ToDouble(sensorless.angle));
		record.joined.push_back(FOCCheck::ToDouble(FOC::LoopAccess::State(loop).theta));
		record.held.push_back(FOCCheck::ToDouble(sensorless.estimator.measure.speed) / static_cast<double>(windowTicks));
		record.iq.push_back(FOCCheck::ToDouble(current.iqReference));
		record.id.push_back(FOCCheck::ToDouble(current.idReference));
		record.frequency.push_back(static_cast<double>(static_cast<int32>(open.increment)) / 4294967296.0 * plantRate);
		record.speed.push_back(rotor.Speed());
	}
	return record;
}


// The bound of an angle difference or a joined angle, per number type (TestLoopHandover.cpp).
template<typename T>
constexpr double StepBound() {
	if constexpr (std::is_same_v<T, double>) {
		return 1e-12;
	} else {
		return 4e-7;
	}
}


// The bound of the open loop's frequency in turns per second over the ramp (4000 float additions, see the header).
template<typename T>
constexpr double RampBound() {
	if constexpr (std::is_same_v<T, double>) {
		return 3e-6;
	} else {
		return 1e-2;
	}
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


// The speed reference in turns per speed period, as the model and the loop take it.
double ReferenceTurnsRun() {
	return ClosedLoop::ElectricalTurnsPerSecond<double>(speedReferenceMech) * ClosedLoop::speedPeriod;
}


// The model's arithmetic for the number type T with the observer's angle bound B (turns) at the Park transform and the speed sum's per-period
// error 2 B (the difference of the period's end angles), and no decoupling. The roundings are those of TestClosedLoadStep.
template<typename T>
ClosedLoop::Arithmetic ArithmeticOf(double angleTurns) {
	ClosedLoop::Arithmetic arithmetic;
	if constexpr (IQType<T>) {
		arithmetic.relative = false;
		arithmetic.roundoff = std::ldexp(1.0, -25);
		arithmetic.referenceTurns = std::ldexp(1.0, -24);
	} else if constexpr (std::is_same_v<T, float>) {
		arithmetic.relative = true;
		arithmetic.roundoff = std::ldexp(1.0, -24);
		arithmetic.referenceTurns = std::ldexp(1.0, -24) * ReferenceTurnsRun();
	} else {
		arithmetic.relative = true;
		arithmetic.roundoff = std::ldexp(1.0, -53);
		arithmetic.referenceTurns = std::ldexp(1.0, -53) * ReferenceTurnsRun();
	}
	arithmetic.sensed = false;
	arithmetic.angleTurns = angleTurns;
	arithmetic.speedSumTurns = 2.0 * angleTurns;
	arithmetic.decoupled = false;
	return arithmetic;
}


// The start on the number type T: the phases, the references and the ramp while starting, the join, the observer's angle after the join
// (check A), the steady states (check B), the load step's transient printed (check C), the limits, the speed reach and the margins.
// What a steady window's checks read: the run, the loaded model with its error table and sizes, check A's per-tick bounds, the observer's
// constants (the base term and the slope), and the first running tick.
struct SteadyContext {
	const StartRecord& record;
	const ClosedLoop::Trajectory& loaded;
	const ClosedLoop::ErrorTable& table;
	const ClosedLoop::Sizes& sizes;
	const std::vector<double>& angleBound;
	double slope;
	double base;
	int j0;
};


// The checks of one steady window, from model index from to model index to: the speed within the model's settled error, and the angle within
// check A's per-tick bound. The window's speed range is printed against B0 / S, the limit above which the constant-speed form does not apply.
void SteadyWindowChecks(const char* name, const char* window, int from, int to, const SteadyContext& context) {
	char label[200];
	double settledError = 0.0;
	double angleError = 0.0;
	double angleBoundMax = 0.0;
	double rateChange = 0.0;
	for (int m = from; m <= to; m++) {
		const double modelError = std::fabs(context.loaded.outputs[static_cast<std::size_t>(m)][ClosedLoop::outputSpeed] - speedReferenceMech);
		settledError = std::fmax(settledError, modelError + ClosedLoop::SpeedBound(context.table, context.sizes, static_cast<std::size_t>(m)));
	}
	double largestSpeedError = 0.0;
	for (int m = from; m <= to; m++) {
		const std::size_t tick = static_cast<std::size_t>(context.j0 + m);
		largestSpeedError = std::fmax(largestSpeedError, std::fabs(context.record.speed[tick - 1] - speedReferenceMech));
	}
	// The steady angle: check A's bound over the window. The constant-speed form B0 + S |held - w| does not apply here: the speed of the steady
	// windows changes within a speed window (the speed loop's period-to-period steps), and its range is above B0 / S, so the range term of check A
	// is the one that holds; the window's speed range is printed with the numbers.
	double windowRange = 0.0;
	for (int m = from; m <= to; m++) {
		const std::size_t tick = static_cast<std::size_t>(context.j0 + m);
		const double bound = context.angleBound[tick];
		angleBoundMax = std::fmax(angleBoundMax, bound);
		angleError = std::fmax(angleError, FOCCheck::CircularError(context.record.run[tick], context.record.truthAngle[tick]) / bound);
		rateChange = std::fmax(rateChange, std::fabs(context.record.truthRate[tick] - context.record.truthRate[tick - 1]));
		double lowest = context.record.truthRate[tick];
		double highest = lowest;
		for (std::size_t j = tick - windowTicks; j <= tick; j++) {
			lowest = std::fmin(lowest, context.record.truthRate[j]);
			highest = std::fmax(highest, context.record.truthRate[j]);
		}
		windowRange = std::fmax(windowRange, highest - lowest);
	}
	std::printf("%s check B, %s: the speed range over a speed window %.4e turn per tick (B0 / S = %.4e, above which the constant-speed form "
		"does not apply)\n", name, window, windowRange, context.base / context.slope);
	std::printf("%s check B, %s: the settled error %.4e rad/s (model and neglected terms), largest speed deviation %.4e rad/s; the angle "
		"check A's bound %.4e turn, the largest error over it %.4f, the largest per-tick speed change %.4e turn per tick\n", name,
		window, settledError, largestSpeedError, angleBoundMax, angleError, rateChange);
	std::snprintf(label, sizeof label, "%s check B, %s: the speed is within the settled error of the reference", name, window);
	FOCCheck::Expect(largestSpeedError <= settledError, label, __LINE__);
	std::snprintf(label, sizeof label, "%s check B, %s: the angle is within check A's bound over the window", name, window);
	FOCCheck::Expect(angleError <= 1.0, label, __LINE__);
}


template<typename T>
void StartChecks(const char* name) {
	const StartRecord record = Simulate<T, &StartHandoverConfig>(runTicks, true);
	const StartRecord quiet = Simulate<T, &StartHandoverConfig>(runTicks, false);
	const FOC::SmoExactTable exact = FOC::SmoExactTable::Build(StartSmoConfig());
	const double slope = SlopeBound(StartSmoConfig(), exact);
	const double base = exact.lagBound + integrationTerm + NumberTypeTerm<T>();
	const int join = record.join;
	char label[200];

	int changes = 0;
	for (int tick = 1; tick < runTicks; tick++) {
		if (record.phase[tick] != record.phase[tick - 1]) {
			changes++;
		}
	}
	std::snprintf(label, sizeof label, "%s the phases are starting, joining, running, each entered once, the join within the timeout (tick %d)",
		name, join);
	FOCCheck::Expect(record.phase[0] == FOC::HandoverPhase::starting && changes == 2 && join > 0 && join < timeoutTicksCount
		&& record.phase[runTicks - 1] == FOC::HandoverPhase::running, label, __LINE__);
	if (join < 0 || !record.hasState) {
		return;
	}

	double maxHeld = 0.0;
	for (int tick = 0; tick < join; tick++) {
		maxHeld = std::fmax(maxHeld, std::fabs(record.iq[tick] - startCurrent) + std::fabs(record.id[tick]));
	}
	std::snprintf(label, sizeof label, "%s the references are held at the start current while starting", name);
	FOCCheck::Report(label, maxHeld, 1e-6, __LINE__);

	double maxRamp = 0.0;
	for (int tick = 0; tick < join; tick++) {
		const double expected = std::fmin(static_cast<double>(tick + 1) * accelerationTurns / plantRate, handoverTurns);
		maxRamp = std::fmax(maxRamp, std::fabs(record.frequency[tick] - expected));
	}
	std::snprintf(label, sizeof label, "%s the open loop's frequency follows the ramp to the handover speed", name);
	FOCCheck::Report(label, maxRamp, RampBound<T>(), __LINE__);

	const double offset = WrappedDifference(record.start[join], record.run[join]);
	std::snprintf(label, sizeof label, "%s the joined angle at the join is the start angle (offset %.4f turn)", name, offset);
	FOCCheck::Report(label, FOCCheck::CircularError(record.joined[join], record.start[join]), StepBound<T>(), __LINE__);
	double maxJoinStep = 0.0;
	for (int tick = join + 1; tick <= join + joinTicksCount; tick++) {
		const double expected = WrappedDifference(record.run[tick], record.run[tick - 1]) - offset / static_cast<double>(joinTicksCount);
		const double actual = WrappedDifference(record.joined[tick], record.joined[tick - 1]);
		maxJoinStep = std::fmax(maxJoinStep, std::fabs(actual - expected));
	}
	std::snprintf(label, sizeof label, "%s the joined step is the run step less offset / joinTicks", name);
	FOCCheck::Report(label, maxJoinStep, StepBound<T>(), __LINE__);

	// Check A: the observer's angle after the join against its bound on the plant's speed trajectory, every tick from the first running tick.
	// The window is the last speed window (the held speed of the tick and the change of the true speed over the window).
	const int j0 = record.stateTick;
	std::snprintf(label, sizeof label, "%s the state is taken at the first running tick, after the join (tick %d)", name, j0);
	FOCCheck::Expect(j0 == join + joinTicksCount, label, __LINE__);
	std::vector<double> angleBound(static_cast<std::size_t>(runTicks), 0.0);
	double largestAngleBound = 0.0;
	double largestAngleError = 0.0;
	double largestAngleRatio = 0.0;
	int largestTick = j0;
	for (int tick = j0; tick < runTicks; tick++) {
		const std::size_t k = static_cast<std::size_t>(tick);
		const std::size_t from = tick >= j0 + windowTicks ? k - windowTicks : static_cast<std::size_t>(j0);
		double lowest = record.truthRate[k];
		double highest = lowest;
		for (std::size_t j = from; j <= k; j++) {
			lowest = std::fmin(lowest, record.truthRate[j]);
			highest = std::fmax(highest, record.truthRate[j]);
		}
		const double bound = base + slope * (std::fabs(record.held[k] - record.truthRate[k]) + (highest - lowest));
		angleBound[k] = bound;
		const double error = FOCCheck::CircularError(record.run[k], record.truthAngle[k]);
		if (error / bound > largestAngleRatio) {
			largestAngleRatio = error / bound;
			largestTick = tick;
		}
		largestAngleError = std::fmax(largestAngleError, error);
		largestAngleBound = std::fmax(largestAngleBound, bound);
	}
	std::printf("%s check A, the observer's angle after the join: base %.4e turn, slope %.4e, largest error %.4e turn (tick %d, the largest "
		"error over its bound %.4f), largest bound %.4e turn\n", name, base, slope, largestAngleError, largestTick, largestAngleRatio,
		largestAngleBound);
	std::snprintf(label, sizeof label, "%s check A (per-tick invariant): the observer's angle satisfies the formula on the plant's trajectory, every tick after the join",
		name);
	FOCCheck::Expect(largestAngleRatio <= 1.0, label, __LINE__);

	// The model from the state at the first running tick (j0): with the run's load, without it, and from zero state (the linearity check).
	const int modelTicks = runTicks - j0;
	const double inertia = plantInertia;
	std::vector<double> torqueLoaded(static_cast<std::size_t>(modelTicks), startLoad);
	std::vector<double> torqueQuiet(static_cast<std::size_t>(modelTicks), startLoad);
	for (int m = 0; m < modelTicks; m++) {
		const int tick = j0 + m;
		if (tick >= loadStepTick && tick < loadReturnTick) {
			torqueLoaded[static_cast<std::size_t>(m)] = stepLoad;
		}
	}
	const ClosedLoop::QLoop start(inertia, record.state);
	const ClosedLoop::Trajectory loaded = ClosedLoop::RunTrajectoryFrom(start, inertia, static_cast<std::size_t>(modelTicks), torqueLoaded);
	const ClosedLoop::Trajectory quietModel = ClosedLoop::RunTrajectoryFrom(start, inertia, static_cast<std::size_t>(modelTicks), torqueQuiet);
	ClosedLoop::QState zeroState;
	zeroState.reference = ReferenceTurnsRun();
	zeroState.decoupled = false;
	std::vector<double> zeroTorque(static_cast<std::size_t>(runTicks), startLoad);
	for (int tick = loadStepTick; tick < loadReturnTick; tick++) {
		zeroTorque[static_cast<std::size_t>(tick)] = stepLoad;
	}
	const std::vector<double> zeroQuiet(static_cast<std::size_t>(runTicks), startLoad);
	const ClosedLoop::Trajectory fromZero = ClosedLoop::RunTrajectoryFrom(ClosedLoop::QLoop(inertia, zeroState), inertia,
		static_cast<std::size_t>(runTicks), zeroTorque);
	const ClosedLoop::Trajectory fromZeroQuiet = ClosedLoop::RunTrajectoryFrom(ClosedLoop::QLoop(inertia, zeroState), inertia,
		static_cast<std::size_t>(runTicks), zeroQuiet);
	double linearity = 0.0;
	for (int m = 0; m < modelTicks; m++) {
		const std::size_t tick = static_cast<std::size_t>(j0 + m);
		const double fromJoin = loaded.outputs[static_cast<std::size_t>(m)][ClosedLoop::outputSpeed]
			- quietModel.outputs[static_cast<std::size_t>(m)][ClosedLoop::outputSpeed];
		const double fromRest = fromZero.outputs[tick][ClosedLoop::outputSpeed] - fromZeroQuiet.outputs[tick][ClosedLoop::outputSpeed];
		linearity = std::fmax(linearity, std::fabs(fromJoin - fromRest));
	}
	std::snprintf(label, sizeof label, "%s the model's load response is the same from the join state and from zero state", name);
	FOCCheck::Report(label, linearity, linearityBound, __LINE__);

	// Check B: the steady windows. The model's speed comes within the band of 2 % of the reference after its last sample outside the band, before
	// the load step and after the load's return; the windows are from there to the step and to the end of the run.
	const double band = reachBand * speedReferenceMech;
	int lastOutsideBefore = -1;
	for (int m = 0; m < loadStepTick - j0; m++) {
		if (std::fabs(quietModel.outputs[static_cast<std::size_t>(m)][ClosedLoop::outputSpeed] - speedReferenceMech) > band) {
			lastOutsideBefore = m;
		}
	}
	int lastOutsideAll = -1;
	for (int m = 0; m < modelTicks; m++) {
		if (std::fabs(loaded.outputs[static_cast<std::size_t>(m)][ClosedLoop::outputSpeed] - speedReferenceMech) > band) {
			lastOutsideAll = m;
		}
	}
	const int preStart = lastOutsideBefore + 1;
	const int preEnd = loadStepTick - j0 - 1;
	const int postStart = std::max(lastOutsideAll + 1, loadReturnTick - j0);
	const int postEnd = modelTicks - 1;
	std::printf("%s check B: the model's settling: before the load step from model index %d (tick %d), after the return from index %d "
		"(tick %d); windows [%d, %d] and [%d, %d]\n", name, preStart, j0 + preStart, postStart, j0 + postStart, preStart, preEnd, postStart,
		postEnd);
	std::snprintf(label, sizeof label, "%s check B: both steady windows start before their end", name);
	FOCCheck::Expect(preStart <= preEnd && postStart < postEnd, label, __LINE__);

	// The model's speed bound for the neglected terms, with the angle bound of check A's largest bound (a given number, not a fixed point).
	const ClosedLoop::Arithmetic arithmetic = ArithmeticOf<T>(largestAngleBound);
	const ClosedLoop::ErrorTable table = ClosedLoop::BuildErrorTableFrom(start, static_cast<std::size_t>(modelTicks));
	const ClosedLoop::DGains dGains = ClosedLoop::BuildDGains();
	const ClosedLoop::Bounds bounds = ClosedLoop::SolveBounds(table, dGains, loaded.envelope, arithmetic, inertia);
	const ClosedLoop::Sizes sizes = ClosedLoop::ComputeSizes(loaded.envelope, bounds, arithmetic, inertia);
	const SteadyContext context{ record, loaded, table, sizes, angleBound, slope, base, j0 };
	if (preStart <= preEnd) {
		SteadyWindowChecks(name, "before the load step", preStart, preEnd, context);
	}
	if (postStart < postEnd) {
		SteadyWindowChecks(name, "after the load's return", postStart, postEnd, context);
	}

	// Check C, printed only: the load step's transient, the difference of the two runs against the difference of the two model runs.
	double largestRunDifference = 0.0;
	double largestModelDifference = 0.0;
	double largestTransientError = 0.0;
	for (int m = loadStepTick - j0; m < modelTicks; m++) {
		const std::size_t tick = static_cast<std::size_t>(j0 + m);
		const double runDifference = record.speed[tick - 1] - quiet.speed[tick - 1];
		const double modelDifference = loaded.outputs[static_cast<std::size_t>(m)][ClosedLoop::outputSpeed]
			- quietModel.outputs[static_cast<std::size_t>(m)][ClosedLoop::outputSpeed];
		largestRunDifference = std::fmax(largestRunDifference, std::fabs(runDifference));
		largestModelDifference = std::fmax(largestModelDifference, std::fabs(modelDifference));
		largestTransientError = std::fmax(largestTransientError, std::fabs(runDifference - modelDifference));
	}
	std::printf("%s check C, the load step (printed, no bound: not derived here): the run's difference peaks at %.5e rad/s, the model's load response at "
		"%.5e rad/s, the largest difference between them %.5e rad/s\n", name, largestRunDifference, largestModelDifference,
		largestTransientError);

	ClosedLoop::ExpectNoLimit(name, record.tally);

	int reach = -1;
	for (int tick = join; tick < runTicks && reach < 0; tick++) {
		if (std::fabs(record.speed[static_cast<std::size_t>(tick)] - speedReferenceMech) <= band) {
			reach = tick;
		}
	}
	std::snprintf(label, sizeof label, "%s the speed reaches 2 %% of the reference within 0.2 s of the join (tick %d, stated envelope)", name,
		reach);
	FOCCheck::Expect(reach >= 0 && reach - join <= reachTicks, label, __LINE__);

	const double referenceRate = ClosedLoop::ElectricalTurnsPerSecond<double>(speedReferenceMech) / plantRate;
	const double handoverRate = handoverTurns / plantRate;
	const double handoverEmf = plantPsi * 2.0 * std::numbers::pi * handoverTurns / 24.0;
	const double referenceEmf = plantPsi * 2.0 * std::numbers::pi * (referenceRate * plantRate) / 24.0;
	const double handoverMargin = BoundaryMargin(handoverRate, 0.25, 0.5, 0.5, handoverEmf);
	const double referenceMargin = BoundaryMargin(referenceRate, 0.25, 0.5, 0.5, referenceEmf);
	std::snprintf(label, sizeof label, "%s the boundary-layer margin is above 1 at the handover speed (%.3g) and the reference (%.3g)", name,
		handoverMargin, referenceMargin);
	FOCCheck::Expect(handoverMargin > 1.0 && referenceMargin > 1.0, label, __LINE__);
}


// The start with the weak start current, which cannot drag the rotor under the load: the handover fails at its timeout, the loop stops, and it
// never joins.
template<typename T>
void WeakStartChecks(const char* name) {
	const StartRecord record = Simulate<T, &WeakHandoverConfig>(timeoutTicksCount + 100, true);
	char label[200];
	std::snprintf(label, sizeof label, "%s the weak start fails at the timeout (tick %d)", name, record.failed);
	FOCCheck::Expect(record.failed == timeoutTicksCount - 1, label, __LINE__);
	std::snprintf(label, sizeof label, "%s the weak start never joins", name);
	FOCCheck::Expect(record.join < 0, label, __LINE__);
	std::snprintf(label, sizeof label, "%s the loop is stopped after the failure: every duty is the zero vector", name);
	FOCCheck::Expect(record.stopped, label, __LINE__);
}


}


int main() {
	SenseChecks<float>("float", 3e-7);
	SenseChecks<IQ<24, 64>>("IQ24", 4e-7);
	SenseChecks<double>("double", 1e-12);
	StartChecks<float>("float");
	StartChecks<IQ<24, 64>>("IQ24");
	StartChecks<double>("double");
	WeakStartChecks<float>("float");
	WeakStartChecks<IQ<24, 64>>("IQ24");
	return FOCCheck::Finish();
}
