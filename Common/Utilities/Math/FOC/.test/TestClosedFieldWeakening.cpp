#include "ClosedLoopHarness.h"
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>


// Scenario (e) of the closed loops, from rest: the field weakening limit is reached by a speed step from rest to 1.25 times the base speed
// (620.4 rad/s mechanical; the base speed is 496 rad/s at the 0.4 per unit limit of the 24 V bus, 9.6 V). The set is a surface machine
// (Ld = Lq), so Mtpa does not apply and the d reference is zero before the limit.
//
// The field weakening bound is the voltage ellipse without resistance (FieldWeakening.h): (Ld id + psi)^2 + (Lq iq)^2 <= (Vlim / w_e)^2. The
// loop forms it each tick from the electrical speed of that tick (the change of the loop's electrical angle) and the q reference of that tick
// (the speed loop's output, which the field weakening step reads after the speed loop has written it). The limit is the float 0.4 in every run
// (an IQ holds 0.4 rounded to Q24), so the test uses the limit each type holds.
//
// The check runs the start-up from rest and, at every tick after the first, recomputes the bound in double from the tick's own speed and the
// loop's own q reference, and compares it with the loop's bound, the loop's limit flag and the inverter's output. Only per-tick invariants are
// checked: a transient of the start-up has no bound from a model, so the speed, id and voltage are not compared with values at an operating
// point (that run is not built, see the report of the closed-loop track).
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
// The stator drop the ellipse leaves out gives an excess of 0.41 percent at the test speed (sqrt(1 + (R id / Vlim)^2) - 1, with id at the
// bound). That excess is at most 2 percent up to 1.8 times the base speed: a fact of the ellipse without resistance, which the header and the
// FOC page state.
//
// The run is 3 s (60000 ticks).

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


int main() {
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
