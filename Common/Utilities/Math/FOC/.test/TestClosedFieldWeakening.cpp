#include "ClosedLoopOperatingPoint.h"
#include "ClosedLoopHarness.h"
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (e) of the closed loops: the field weakening limit of a surface machine (Ld = Lq, so Mtpa does not apply and the d reference is
// zero before the limit). The limit is 0.4 per unit of the 24 V bus (9.6 V), the base speed is 496 rad/s, and the scenario runs at 1.25 times
// it (620.4 rad/s mechanical). The bound is the voltage ellipse without resistance (FieldWeakening.h): (Ld id + psi)^2 + (Lq iq)^2 <=
// (Vlim / w_e)^2. The stator drop the ellipse leaves out gives an excess of 0.41 percent at this speed, sqrt(1 + (R id / Vlim)^2) - 1, which
// is at most 2 percent up to 1.8 times the base speed: a fact of the ellipse without resistance.
//
// Two runs, each in double, float and IQ<24, 64>.
//
// (a) At the operating point. The run starts at the equilibrium, computed before the run from the equations: the speed at its reference, iq
// at zero (no load torque), id at the bound, and the dq voltages the plant needs with its resistance, so the 0.41 percent excess is part of
// the equilibrium. Every state is set to its equilibrium value: the plant's speed and d current through the builder's blocks
// (SetInitialSpeed, SetInitialCurrents); the loop's integrators through the PI's tracking; the held speed reference; the speed estimate's
// angle history; and the decoupling's previous angle. The run holds for 2000 ticks (0.1 s), then steps the speed reference by 1 percent (still
// in field weakening: 6.2 rad/s mechanical), and runs 10000 ticks in all. The step is 1 percent because the second-order terms of the bound
// grow with its square: at 2 percent the q reference reaches 0.46 A and the bound of the d current is 0.066 A, above the 0.034 A that the
// voltage limit probe moves the d current by. Each tick, the speed, the d and q currents, the q reference and the applied voltage are
// compared with the linearized model of ClosedLoopOperatingPoint.h, within the bound of SolveOpBounds. The bound is the sum over the terms
// the model does not have of each term's size times its response: the second-order terms of the bound (its remainder in the speed and in
// the q reference), the residual of the plant's and the decoupling's cross products over a tick, the Runge-Kutta error of the plant, and the
// rounding of each operation of the number type. The checks are the id, iq, speed, q reference and both voltages at every tick, the magnitude
// of the voltage against its linearization, the limit flag on every tick, the modulator's linear range, and the inverter's limit.
//
// (b) From rest. The start-up reaches the field weakening limit from rest, where the speed PI saturates, so no linear model bounds it. Its
// checks are the per-tick invariants of the bound, which hold at every tick. The check runs the start-up from rest and, at every tick after the
// first, recomputes the bound in double from the tick's own speed and the loop's own q reference, and compares it with the loop's bound, the
// loop's limit flag and the inverter's output.
//
// The invariants, each at every tick:
//   (1) The loop's d range and q limit are the ellipse's at the tick's speed, within the number-type term of each (below).
//   (2) The loop's limit flag (VoltageLimited) agrees with the recomputation: set exactly when the q reference is beyond the q limit, or the
//       d reference (zero) is beyond the d range. A tick on which a reference is within its term of a bound is not compared.
//   (3) The id reference never exceeds the recomputed upper bound: the loop's upper bound is not above the recomputed one by more than its term.
//   (4) No clamp of the inverter acts: the applied voltage magnitude stays below Vdc / sqrt3, the inverter's own limit (13.86 V).
//
// The number-type terms (each in A):
//   the speed: an electrical angle of a tick is rounded by the mechanical rounding (float: 2^-21 turns, the product in [4, 8) being rounded to
//   2^-22; IQ: 2^-22 turns; double: 2^-50 turns). Two end angles carry twice that, so the tick's electrical speed has the relative error
//   e = 2 angle / (turns per tick), and the radius R = limit / w_e has the same relative error.
//   the q reference: a float rounds it relative to its value (2^-24), an IQ to half an LSB of Q24 (2^-25 per unit), a double to 2^-53.
//   the q limit: L_q iq_limit = R, so its term is R e / L plus the reference term of its corners (linear, the limit is linear in R).
//   the d range: its half width is sqrt(R^2 - (L iq)^2) / L, whose radicand is near zero when the q reference is at its limit. The change of
//   a square root is bounded by |sqrt(a) - sqrt(b)| <= min(sqrt(|a - b|), |a - b| / sqrt(a)), with |a - b| from the change of R and of L iq,
//   so the d range's term is that root over L, plus the bound's own rounding (4 roundings of its steps: relative in a float or double, and of
//   the four steps of an IQ, 2^-24 per unit).
//
// Run (b) is 3 s (60000 ticks).

namespace {


constexpr double limitPerUnit = 0.4;
constexpr double baseElectrical = limitPerUnit * ClosedLoop::busVolts / ClosedLoop::flux;
constexpr double baseMechanical = baseElectrical / static_cast<double>(ClosedLoop::polePairs);
constexpr double reference = 1.25 * baseMechanical;
constexpr std::size_t ticks = 60000;
constexpr double inductance = ClosedLoop::inductance;
constexpr double flux = ClosedLoop::flux;
constexpr double currentBase = ClosedLoop::currentBase;


// The number type's rounding: the electrical angle of a tick, the q reference (relative in a float and a double, absolute in an IQ), the
// bound's own steps (relative), and the limit the loop holds (V).
struct Rounding {
	double limitVolts = 0.0;
	double angleTurns = 0.0;
	double iqPerUnit = 0.0;
	bool relative = false;
	double boundSteps = 0.0;
};


// The ellipse at an electrical speed (rad/s) and a q reference (A): the q limit and the d range, in A. The q reference is clamped to the q
// limit before the d range is formed, as the loop does.
struct Ellipse {
	double iqLimit = 0.0;
	double idLow = 0.0;
	double idHigh = 0.0;
};


Ellipse EllipseOf(double electricalSpeed, double iqReference, double limit) {
	Ellipse ellipse;
	const double radius = limit / electricalSpeed;
	ellipse.iqLimit = radius / inductance;
	const double iq = std::clamp(iqReference, -ellipse.iqLimit, ellipse.iqLimit);
	const double radicand = radius * radius - (inductance * iq) * (inductance * iq);
	const double root = std::sqrt(std::max(radicand, 0.0));
	const double centre = -flux / inductance;
	ellipse.idLow = centre - root / inductance;
	ellipse.idHigh = centre + root / inductance;
	return ellipse;
}


// The electrical speed of a tick, rad/s, from the shaft angles (rad, unwrapped) at the start of the previous tick and of this one. The loop's own
// estimate takes the mechanical angle wrapped to one turn (the harness does it), so the difference is formed the same way: wrapped to one
// turn, then changed to the short way. An unwrapped difference of about 1800 rad would carry a rounding of 4e-13 rad, larger than the loop's.
double ElectricalSpeedOf(double previousRadians, double radians) {
	const double turnsNow = radians / (2.0 * ClosedLoop::pi);
	const double turnsPrevious = previousRadians / (2.0 * ClosedLoop::pi);
	double change = (turnsNow - std::floor(turnsNow)) - (turnsPrevious - std::floor(turnsPrevious));
	if (change > 0.5) {
		change -= 1.0;
	}
	if (change < -0.5) {
		change += 1.0;
	}
	return static_cast<double>(ClosedLoop::polePairs) * change * 2.0 * ClosedLoop::pi / ClosedLoop::tickTime;
}


// The rounding of the q reference in A at the reference's value.
double ReferenceStep(const Rounding& rounding, double iqReference) {
	return rounding.relative ? rounding.iqPerUnit * std::fabs(iqReference) : rounding.iqPerUnit * currentBase;
}


// The rounding of a bound's own steps in A, at the bound's value.
double StepsOf(const Rounding& rounding, double boundValue) {
	return rounding.relative ? rounding.boundSteps * std::fabs(boundValue) : rounding.boundSteps * currentBase;
}


// The relative error of the radius from the speed's rounding.
double RelativeSpeedError(const Rounding& rounding, double electricalSpeed) {
	const double turnsPerTick = electricalSpeed * ClosedLoop::tickTime / (2.0 * ClosedLoop::pi);
	return 2.0 * rounding.angleTurns / turnsPerTick;
}


// The term of the q limit: the largest change of the limit over the corners of the speed and the reference rounding, and the bound's steps.
double QLimitTerm(double electricalSpeed, double iqReference, const Rounding& rounding) {
	const double relative = RelativeSpeedError(rounding, electricalSpeed);
	const double step = ReferenceStep(rounding, iqReference);
	const double expected = EllipseOf(electricalSpeed, iqReference, rounding.limitVolts).iqLimit;
	double largest = 0.0;
	for (double speedSign : { -1.0, 1.0 }) {
		for (double iqSign : { -1.0, 1.0 }) {
			const double corner = EllipseOf(electricalSpeed * (1.0 + speedSign * relative), iqReference + iqSign * step,
				rounding.limitVolts).iqLimit;
			largest = std::max(largest, std::fabs(corner - expected));
		}
	}
	return largest + StepsOf(rounding, expected);
}


// The term of the d range (both bounds, which are centre -+ root / L): the root's change over the rounding of R (the speed) and of L iq (the
// q limit and the q reference), and the bound's steps at the bound's value.
double DRangeTerm(double electricalSpeed, double iqReference, const Rounding& rounding, double boundValue) {
	const double relative = RelativeSpeedError(rounding, electricalSpeed);
	const double radius = rounding.limitVolts / electricalSpeed;
	const double iqLimit = radius / inductance;
	const double x = inductance * std::clamp(iqReference, -iqLimit, iqLimit);
	const double radicand = radius * radius - x * x;
	const double dRadius = radius * relative;
	const double dIq = ReferenceStep(rounding, iqReference) + dRadius / inductance;
	const double dx = inductance * dIq;
	const double dRadicand = 2.0 * radius * dRadius + 2.0 * std::fabs(x) * dx + 4.0 * rounding.boundSteps * (radius * radius + x * x);
	const double rootOfRadicand = std::sqrt(std::max(radicand, 0.0));
	double root = std::sqrt(dRadicand);
	if (rootOfRadicand > 0.0) {
		root = std::min(root, dRadicand / rootOfRadicand);
	}
	return root / inductance + StepsOf(rounding, boundValue);
}


template<typename T>
void Run(const char* name, const Rounding& rounding) {
	ClosedLoop::Plant plant;
	ClosedLoop::FieldLoopOf<T> loop;
	const ResultStatus limitStatus = loop.SetVoltageLimit(0.4f);
	FOCCheck::Expect(limitStatus == ResultStatus::ok, "field weakening: the voltage limit is accepted", __LINE__);
	const ResultStatus speedStatus = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(reference));
	FOCCheck::Expect(speedStatus == ResultStatus::ok, "field weakening: the speed reference is accepted", __LINE__);

	using Config = typename decltype(loop)::Config;
	using Field = typename Config::template Found<FOC::Tag::FieldWeakening>;
	using Current = typename Config::template Found<FOC::Tag::CurrentLoop>;

	double largestHigh = -1.0e300;
	double largestLow = -1.0e300;
	double largestLimit = -1.0e300;
	std::size_t checked = 0;
	std::size_t boundary = 0;
	std::size_t flagMismatch = 0;
	std::size_t upperExceeded = 0;
	std::size_t limitedTicks = 0;
	std::size_t unresolved = 0;
	double largestMagnitude = 0.0;
	double previousAngle = 0.0;

	for (std::size_t tick = 0; tick < ticks; tick++) {
		const double angleBefore = plant.template Get<Simulation::Rotor>().ThetaM();
		ClosedLoop::Tick(plant, loop);
		if (tick > 0) {
			const double electricalSpeed = std::fabs(ElectricalSpeedOf(previousAngle, angleBefore));
			const auto& bounds = FOC::LoopAccess::ConstDataOf<Field>(loop).bounds;
			const auto& current = FOC::LoopAccess::ConstDataOf<Current>(loop);
			const double iqReference = FOCCheck::ToDouble(current.iqReference) * currentBase;
			const double idReference = FOCCheck::ToDouble(current.idReference) * currentBase;
			// The bound is compared where the speed's rounding is at most half the speed. Below that the tick's speed is not resolved by the
			// angles (the rounding is larger than the speed), and the radius has no usable linearization; those ticks are counted.
			if (electricalSpeed > 0.0 && bounds.idBound && bounds.iqBound && RelativeSpeedError(rounding, electricalSpeed) >= 0.5) {
				unresolved++;
			} else if (electricalSpeed > 0.0 && bounds.idBound && bounds.iqBound) {
				const Ellipse expected = EllipseOf(electricalSpeed, iqReference, rounding.limitVolts);
				const double high = FOCCheck::ToDouble(bounds.idHigh) * currentBase;
				const double low = FOCCheck::ToDouble(bounds.idLow) * currentBase;
				const double limitA = FOCCheck::ToDouble(bounds.iqLimit) * currentBase;
				const double highTerm = DRangeTerm(electricalSpeed, iqReference, rounding, expected.idHigh);
				const double lowTerm = DRangeTerm(electricalSpeed, iqReference, rounding, expected.idLow);
				const double limitTerm = QLimitTerm(electricalSpeed, iqReference, rounding);
				largestHigh = std::max(largestHigh, std::fabs(high - expected.idHigh) - highTerm);
				largestLow = std::max(largestLow, std::fabs(low - expected.idLow) - lowTerm);
				largestLimit = std::max(largestLimit, std::fabs(limitA - expected.iqLimit) - limitTerm);
				if (high > expected.idHigh + highTerm) {
					upperExceeded++;
				}
				const bool nearBoundary = std::fabs(std::fabs(iqReference) - expected.iqLimit) <= limitTerm
					|| std::fabs(idReference - expected.idHigh) <= highTerm || std::fabs(idReference - expected.idLow) <= lowTerm;
				const bool beyond = std::fabs(iqReference) > expected.iqLimit || idReference > expected.idHigh || idReference < expected.idLow;
				if (nearBoundary) {
					boundary++;
				} else {
					checked++;
					if (beyond != loop.VoltageLimited()) {
						flagMismatch++;
					}
				}
				if (loop.VoltageLimited()) {
					limitedTicks++;
				}
			}
		}
		previousAngle = angleBefore;
		const double magnitude = std::sqrt(std::pow(plant.template Get<Simulation::Inverter>().AppliedD(), 2)
			+ std::pow(plant.template Get<Simulation::Inverter>().AppliedQ(), 2));
		largestMagnitude = std::max(largestMagnitude, magnitude);
	}

	std::printf("%s: %zu ticks compared with the recomputed bound, %zu within a term of a bound (not compared), %zu ticks limited\n", name,
		checked, boundary, limitedTicks);
	std::printf("%s: largest excess over the terms (negative is inside): d high %.3e A, d low %.3e A, q limit %.3e A\n", name, largestHigh,
		largestLow, largestLimit);
	std::printf("%s: %zu ticks at a speed whose rounding is at least half the speed (not compared)\n", name, unresolved);
	std::printf("%s: largest applied voltage %.6f V, inverter limit %.6f V\n", name, largestMagnitude, ClosedLoop::busVolts / std::sqrt(3.0));

	char label[160];
	std::snprintf(label, sizeof(label), "%s field weakening: the run has ticks at a speed past the limit", name);
	FOCCheck::Expect(checked > 1000, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s field weakening: the loop's bounds are the ellipse's within the number-type terms", name);
	FOCCheck::Expect(largestHigh <= 0.0 && largestLow <= 0.0 && largestLimit <= 0.0, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s field weakening: the id reference never exceeds the recomputed bound", name);
	FOCCheck::Expect(upperExceeded == 0, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s field weakening: the limit flag agrees with the recomputed bound", name);
	FOCCheck::Expect(flagMismatch == 0, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s field weakening: no clamp of the inverter acts", name);
	FOCCheck::Expect(largestMagnitude < ClosedLoop::busVolts / std::sqrt(3.0), label, __LINE__);
}


}


namespace {


namespace Op = ClosedLoop::Operating;


constexpr std::size_t holdTicks = 2000;
constexpr std::size_t operatingTicks = 10000;
constexpr double stepFraction = 0.01;
constexpr double stepTurnsPerPeriod = stepFraction * Op::turnsPerPeriod;


// The plant of run (a): the harness's chain with the speed and the d current of the equilibrium set on its blocks, before the plant is built.
using OperatingPlant = Simulation::Plant<+[] {
	auto builder = Simulation::PlantBuilder<double>()
		.Add<Simulation::Pmsm>(Simulation::Pmsm<double>::Parameters{ ClosedLoop::resistance, ClosedLoop::inductance, ClosedLoop::inductance,
			ClosedLoop::flux, ClosedLoop::polePairs })
		.Add<Simulation::Rotor>()
			.Inertia(ClosedLoop::rotorInertia)
		.Add<Simulation::ConstantLoad>()
		.Add<Simulation::Inverter>()
			.DcBus(ClosedLoop::busVolts)
		.Add<Simulation::CurrentSense>()
		.Substeps(4);
	builder.blocks.template Get<Simulation::Pmsm<double>>().SetInitialCurrents(Op::idEquilibrium, 0.0);
	builder.blocks.template Get<Simulation::Rotor<double>>().SetInitialSpeed(Op::mechanicalSpeed);
	return builder;
}>;


// The largest error of a quantity, in the hold (the first holdTicks) and in the step, with the bound at that tick and the count of ticks
// over the bound.
struct Track {
	const char* name = "";
	double largest[2] = { 0.0, 0.0 };
	double bound[2] = { 0.0, 0.0 };
	std::size_t where[2] = { 0, 0 };
	std::size_t exceeded[2] = { 0, 0 };


	void Add(std::size_t tick, double error, double limit) {
		const std::size_t part = tick < holdTicks ? 0 : 1;
		if (error > largest[part]) {
			largest[part] = error;
			bound[part] = limit;
			where[part] = tick;
		}
		if (!(error <= limit)) {
			exceeded[part]++;
		}
	}


	void Print() const {
		const char* parts[2] = { "hold", "step" };
		for (std::size_t part = 0; part < 2; part++) {
			std::printf("%s %s: largest error %.4e at tick %zu (t = %.4f s), bound there %.4e, ticks over the bound %zu\n", name, parts[part],
				largest[part], where[part], static_cast<double>(where[part]) * ClosedLoop::tickTime, bound[part], exceeded[part]);
		}
	}


	bool Passed() const {
		return exceeded[0] == 0 && exceeded[1] == 0;
	}
};


// The equilibrium of the loop's states, set before the run: the controllers' integrators through the tracking of the PI (the reference equal
// to the feedback, so the output is the integrator), the held speed reference, the angle histories, and the loop's voltage limit.
template<typename T>
void SetOperatingState(ClosedLoop::FieldLoopOf<T>& loop) {
	using Config = typename ClosedLoop::FieldLoopOf<T>::Config;
	using Current = typename Config::template Found<FOC::Tag::CurrentLoop>;
	using Speed = typename Config::template Found<FOC::Tag::SpeedLoop>;

	FOCCheck::Expect(loop.SetVoltageLimit(0.4f) == ResultStatus::ok, "operating point: the voltage limit is accepted", __LINE__);
	FOCCheck::Expect(loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(Op::mechanicalSpeed)) == ResultStatus::ok,
		"operating point: the speed reference is accepted", __LINE__);

	const T previousTurns = FOCCheck::FromDouble<T>(1.0 - Op::turnsPerTick);
	typename Current::template Data<T, Config>& current = FOC::LoopAccess::template DataOf<Current>(loop);
	// The d integrator holds the d voltage of the equilibrium (the PI's output with the error zero), so the reference is the equilibrium's d
	// current, equal to the feedback, and the tracked value is vd / Vbus.
	const T idState = FOCCheck::FromDouble<T>(Op::idPUEquilibrium);
	const T dIntegrator = FOCCheck::FromDouble<T>(Op::vdEquilibrium / ClosedLoop::busVolts);
	current.idController.SetReference(idState).SetFeedback(idState).SetTracking(true, dIntegrator).Resolve();
	current.idController.SetTracking(false, T(0));
	const T iqState = T(0);
	current.iqController.SetReference(iqState).SetFeedback(iqState).SetTracking(true, iqState).Resolve();
	current.iqController.SetTracking(false, T(0));
	current.previous = previousTurns;
	current.primed = true;

	typename Speed::template Data<T, Config>& speed = FOC::LoopAccess::template DataOf<Speed>(loop);
	speed.controller.SetReference(speed.reference).SetFeedback(speed.reference).SetTracking(true, T(0)).Resolve();
	speed.controller.SetTracking(false, T(0));
	speed.accumulated = T(0);
	speed.previous = previousTurns;
	speed.primed = true;
	speed.counter = 0;
	speed.speed = speed.reference;
}


// Run (a) in the number type T: the loop from the equilibrium, the hold and the speed step, each tick against the model and its bounds.
template<typename T>
void RunOperating(const char* name, const Op::OpArithmetic& arithmetic, const Op::OpPlant& plantModel,
	const std::vector<Op::OpOutputs>& model, const Op::OpTable& table, const Op::OpMagnitudes& envelope) {
	const Op::OpBounds bounds = Op::SolveOpBounds(table, envelope, arithmetic, plantModel);

	OperatingPlant plant;
	ClosedLoop::FieldLoopOf<T> loop;
	SetOperatingState<T>(loop);
	using Config = typename decltype(loop)::Config;
	using Current = typename Config::template Found<FOC::Tag::CurrentLoop>;

	const double vdEquilibrium = Op::vdEquilibrium;
	const double vqEquilibrium = Op::vqEquilibrium;
	const double magnitudeEquilibrium = std::sqrt(vdEquilibrium * vdEquilibrium + vqEquilibrium * vqEquilibrium);
	const double normalD = vdEquilibrium / magnitudeEquilibrium;
	const double normalQ = vqEquilibrium / magnitudeEquilibrium;

	Track id{ "d current" };
	Track iq{ "q current" };
	Track speedTrack{ "speed" };
	Track iqRef{ "q reference" };
	Track vdTrack{ "d voltage" };
	Track vqTrack{ "q voltage" };
	Track magnitudeTrack{ "voltage magnitude" };
	std::size_t unlimited = 0;
	std::size_t modulatorClamped = 0;
	std::size_t inverterClamped = 0;
	double largestMagnitude = 0.0;

	for (std::size_t tick = 0; tick < operatingTicks; tick++) {
		if (tick == holdTicks) {
			FOCCheck::Expect(loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(Op::mechanicalSpeed * (1.0 + stepFraction)))
				== ResultStatus::ok, "operating point: the speed step is accepted", __LINE__);
		}
		const Op::OpOutputs& now = model[tick];
		const double idRun = plant.template Get<Simulation::Pmsm>().CurrentD();
		const double iqRun = plant.template Get<Simulation::Pmsm>().CurrentQ();
		const double speedRun = plant.template Get<Simulation::Rotor>().Speed();
		id.Add(tick, std::fabs((idRun - Op::idEquilibrium) - now[Op::opOutId]), Op::OpBoundAt(table, bounds.sizes, Op::opOutId, tick));
		iq.Add(tick, std::fabs(iqRun - now[Op::opOutIq]), Op::OpBoundAt(table, bounds.sizes, Op::opOutIq, tick));
		speedTrack.Add(tick, std::fabs((speedRun - Op::mechanicalSpeed) - now[Op::opOutOmega]),
			Op::OpBoundAt(table, bounds.sizes, Op::opOutOmega, tick));

		ClosedLoop::Tick(plant, loop);

		const double iqRefRun = FOCCheck::ToDouble(FOC::LoopAccess::ConstDataOf<Current>(loop).iqReference) * ClosedLoop::currentBase;
		const double vdRun = FOCCheck::ToDouble(FOC::LoopAccess::State(loop).vd) * ClosedLoop::busVolts;
		const double vqRun = FOCCheck::ToDouble(FOC::LoopAccess::State(loop).vq) * ClosedLoop::busVolts;
		iqRef.Add(tick, std::fabs(iqRefRun - now[Op::opOutIqRef]), Op::OpBoundAt(table, bounds.sizes, Op::opOutIqRef, tick));
		vdTrack.Add(tick, std::fabs((vdRun - vdEquilibrium) - now[Op::opOutVd]), Op::OpBoundAt(table, bounds.sizes, Op::opOutVd, tick));
		vqTrack.Add(tick, std::fabs((vqRun - vqEquilibrium) - now[Op::opOutVq]), Op::OpBoundAt(table, bounds.sizes, Op::opOutVq, tick));

		// The magnitude against its linearization at the equilibrium, with the second-order remainder |dv|^2 / |v0| of the norm.
		const double magnitudeRun = std::sqrt(vdRun * vdRun + vqRun * vqRun);
		const double magnitudeModel = magnitudeEquilibrium + normalD * now[Op::opOutVd] + normalQ * now[Op::opOutVq];
		const double magnitudeBound = std::fabs(normalD) * Op::OpBoundAt(table, bounds.sizes, Op::opOutVd, tick)
			+ std::fabs(normalQ) * Op::OpBoundAt(table, bounds.sizes, Op::opOutVq, tick)
			+ (bounds.magnitude[Op::opOutVd] * bounds.magnitude[Op::opOutVd] + bounds.magnitude[Op::opOutVq] * bounds.magnitude[Op::opOutVq])
			/ magnitudeEquilibrium;
		magnitudeTrack.Add(tick, std::fabs(magnitudeRun - magnitudeModel), magnitudeBound);

		if (!loop.VoltageLimited()) {
			unlimited++;
		}
		if (magnitudeRun / ClosedLoop::busVolts >= 0.5) {
			modulatorClamped++;
		}
		largestMagnitude = std::max(largestMagnitude, magnitudeRun);
		if (magnitudeRun >= ClosedLoop::busVolts / std::sqrt(3.0)) {
			inverterClamped++;
		}
	}

	std::printf("%s: equilibrium |v| %.6f V, largest applied %.6f V, inverter limit %.6f V\n", name, magnitudeEquilibrium, largestMagnitude,
		ClosedLoop::busVolts / std::sqrt(3.0));
	const Track* tracks[] = { &id, &iq, &speedTrack, &iqRef, &vdTrack, &vqTrack, &magnitudeTrack };
	for (const Track* track : tracks) {
		track->Print();
	}

	char label[200];
	for (const Track* track : tracks) {
		std::snprintf(label, sizeof(label), "%s operating point: the %s within its bound of the model", name, track->name);
		FOCCheck::Expect(track->Passed(), label, __LINE__);
	}
	std::snprintf(label, sizeof(label), "%s operating point: the loop's voltage limit acts on every tick", name);
	FOCCheck::Expect(unlimited == 0, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s operating point: the modulator stays in its linear range", name);
	FOCCheck::Expect(modulatorClamped == 0, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s operating point: no clamp of the inverter acts", name);
	FOCCheck::Expect(inverterClamped == 0, label, __LINE__);
}


}


int main() {
	{
		const Op::OpGains gains = Op::MakeOpGains();
		const Op::OpPlant plantModel = Op::MakeOpPlant();
		const std::vector<Op::OpOutputs> model = Op::OpTrajectory(gains, plantModel, stepTurnsPerPeriod, holdTicks, operatingTicks);
		const Op::OpMagnitudes envelope = Op::OpEnvelope(model);
		const Op::OpTable table = Op::BuildOpTable(gains, plantModel, operatingTicks);

		std::printf("operating point: w %.4f rad/s (mechanical %.4f), s %.6e turns per tick, id %.6f A, vd %.6f V, vq %.6f V\n",
			Op::electricalSpeed, Op::mechanicalSpeed, Op::turnsPerTick, Op::idEquilibrium, Op::vdEquilibrium, Op::vqEquilibrium);
		std::printf("operating point: the d bound's slope %.6e A per turn of a tick, the speed step %.4f rad/s (mechanical)\n",
			Op::fwSlope, stepFraction * Op::mechanicalSpeed);

		Op::OpArithmetic doubleType;
		doubleType.relative = true;
		doubleType.roundoff = std::ldexp(1.0, -53);
		doubleType.angleTurns = std::ldexp(1.0, -50);
		RunOperating<double>("double", doubleType, plantModel, model, table, envelope);

		Op::OpArithmetic floatType;
		floatType.relative = true;
		floatType.roundoff = std::ldexp(1.0, -24);
		floatType.angleTurns = std::ldexp(1.0, -21);
		RunOperating<float>("float", floatType, plantModel, model, table, envelope);

		Op::OpArithmetic iqType;
		iqType.relative = false;
		iqType.roundoff = std::ldexp(1.0, -25);
		iqType.angleTurns = std::ldexp(1.0, -22);
		iqType.referenceTurns = std::ldexp(1.0, -24);
		iqType.limitOffset = std::fabs(FOCCheck::Quantized<IQ<24, 64>>(static_cast<double>(0.4f)) - Op::limitPU);
		RunOperating<IQ<24, 64>>("IQ<24, 64>", iqType, plantModel, model, table, envelope);
	}

	// The limit is set as the float 0.4 in every run: a double and a float hold 0.4f, and an IQ holds 0.4f rounded to Q24.
	const double floatLimit = static_cast<double>(0.4f) * ClosedLoop::busVolts;
	const double iqLimit = FOCCheck::Quantized<IQ<24, 64>>(static_cast<double>(0.4f)) * ClosedLoop::busVolts;

	Rounding doubleType;
	doubleType.limitVolts = floatLimit;
	doubleType.angleTurns = std::ldexp(1.0, -50);
	doubleType.iqPerUnit = std::ldexp(1.0, -53);
	doubleType.relative = true;
	doubleType.boundSteps = 16.0 * std::ldexp(1.0, -53);

	Rounding floatType;
	floatType.limitVolts = floatLimit;
	floatType.angleTurns = std::ldexp(1.0, -21);
	floatType.iqPerUnit = std::ldexp(1.0, -24);
	floatType.relative = true;
	floatType.boundSteps = 16.0 * std::ldexp(1.0, -24);

	Rounding iqType;
	iqType.limitVolts = iqLimit;
	iqType.angleTurns = std::ldexp(1.0, -22);
	iqType.iqPerUnit = std::ldexp(1.0, -25);
	iqType.relative = false;
	iqType.boundSteps = 16.0 * std::ldexp(1.0, -25);

	Run<double>("double", doubleType);
	Run<float>("float", floatType);
	Run<IQ<24, 64>>("IQ<24, 64>", iqType);

	return FOCCheck::Finish();
}
