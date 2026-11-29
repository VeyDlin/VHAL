#include "ClosedLoopHarness.h"
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Math/Simulation/Electrical/Inverter.h>
#include <cmath>
#include <cstdio>


// Scenario (e) of the closed loops: field weakening above base speed on the sourced maxon set (a surface machine, Ld = Lq, so Mtpa does
// not apply and the id reference is zero before the limit). The voltage limit is 0.4 per unit of the 24 V bus, 9.6 V. The FieldWeakening
// bound is the voltage ellipse without resistance (FieldWeakening.h): (Ld id + psi)^2 + (Lq iq)^2 <= (Vlim / w_e)^2.
//
// Derived values, before the run:
//   base speed (electrical):      w_base = Vlim Vbus / psi = 9.6 / 2.418e-3 = 3970 rad/s; mechanical: w_base / p = 496 rad/s.
//   test speed:                   1.25 w_base = 620.4 rad/s (mechanical), so R = Vlim Vbus / w_e = psi / 1.25 = 0.8 psi.
//   the id bound at iq = 0:       id* = (R - psi) / Ld = -0.2 psi / Ld = -1.691 A, the upper bound the id reference 0 is clamped to.
//   the voltage at the bound:     vq = w_e (Ld id* + psi) = w_e R = Vlim Vbus exactly, and vd = Rs id* (the stator drop, which the
//                                 ellipse omits): |v| = Vlim Vbus sqrt(1 + (Rs id* / (Vlim Vbus))^2), so the excess over the limit is
//                                 sqrt(1 + (0.2 Rs psi / (Ld Vlim Vbus))^2) - 1 = 0.41 percent. The design's margin is 2 percent: the
//                                 excess is at most 2 percent up to 1.8 times the base speed (where the ellipse radius is psi - 1.08 mWb),
//                                 so the 2 percent bound holds at the test speed by the margin of 1.6 points.
// The test checks the run against these values:
//   (1) the speed reaches the reference within 1 percent after 3 s, and the voltage limit acted on the last tick (VoltageLimited);
//   (2) the steady d current equals the formula id* within 2 percent of |id*|;
//   (3) the applied voltage magnitude is at the limit: at least the limit less 0.5 percent (the integral action holds the bound), and at
//       most the limit plus 2 percent (the design margin);
//   (4) the measured excess agrees with the stator-drop model (the excess of the formula with the measured id) within 0.2 points.
//
// The bound on the resistive drop is the library's own approximation: FieldWeakening.h states that it has no resistance. The check (3)
// measures that approximation on this set, so its size is reported.
//
// Run time: 60000 ticks, a few tens of milliseconds in a host Release build.


namespace {


constexpr double limitPerUnit = 0.4;
constexpr double limitVolts = limitPerUnit * ClosedLoop::busVolts;
constexpr double baseElectrical = limitVolts / ClosedLoop::flux;
constexpr double baseMechanical = baseElectrical / static_cast<double>(ClosedLoop::polePairs);
constexpr double reference = 1.25 * baseMechanical;
constexpr std::size_t ticks = 60000;


// The id bound of the ellipse at iq = 0 and the mechanical speed w (rad/s): (R - psi) / Ld, R = Vlim Vbus / (p w).
double IdBound(double mechanicalRadPerSecond) {
	const double radius = limitVolts / (static_cast<double>(ClosedLoop::polePairs) * mechanicalRadPerSecond);
	return (radius - ClosedLoop::flux) / ClosedLoop::inductance;
}


}


int main() {
	const double idBound = IdBound(reference);
	const double stratorDrop = ClosedLoop::resistance * idBound;
	const double modelExcess = std::sqrt(1.0 + (stratorDrop / limitVolts) * (stratorDrop / limitVolts)) - 1.0;
	std::printf("derived: base %.2f rad/s mechanical, reference %.2f rad/s, id bound %.4f A, stator drop %.4f V, model excess %.5f\n",
		baseMechanical, reference, idBound, stratorDrop, modelExcess);
	FOCCheck::Expect(modelExcess <= 0.02, "field weakening: the derived excess is within the 2 percent margin", __LINE__);

	ClosedLoop::Plant plant;
	ClosedLoop::FieldLoopOf<double> loop;
	const ResultStatus limitStatus = loop.SetVoltageLimit(limitPerUnit);
	FOCCheck::Expect(limitStatus == ResultStatus::ok, "field weakening: the voltage limit is accepted", __LINE__);
	const ResultStatus speedStatus = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond(reference));
	FOCCheck::Expect(speedStatus == ResultStatus::ok, "field weakening: the speed reference is accepted", __LINE__);

	for (std::size_t tick = 0; tick < ticks; tick++) {
		ClosedLoop::Tick(plant, loop);
	}

	const double speed = plant.Get<Simulation::Rotor>().Speed();
	const double sensedD = plant.Get<Simulation::Pmsm>().CurrentD();
	const double appliedD = plant.Get<Simulation::Inverter>().AppliedD();
	const double appliedQ = plant.Get<Simulation::Inverter>().AppliedQ();
	const double magnitude = std::sqrt(appliedD * appliedD + appliedQ * appliedQ);
	const double excess = magnitude / limitVolts - 1.0;
	const double formulaId = IdBound(speed);

	std::printf("field weakening: speed %.3f rad/s, id %.4f A (formula %.4f A), applied vd %.4f V, vq %.4f V, |v| %.4f V (limit %.4f V)\n",
		speed, sensedD, formulaId, appliedD, appliedQ, magnitude, limitVolts);
	std::printf("field weakening: excess over the limit %.5f (model %.5f), limit acted: %s\n", excess, modelExcess,
		loop.VoltageLimited() ? "yes" : "no");

	FOCCheck::Report("field weakening: the speed within 1 percent of the reference", std::fabs(speed - reference) / reference, 0.01, __LINE__);
	FOCCheck::Expect(loop.VoltageLimited(), "field weakening: the voltage limit acted on the last tick", __LINE__);
	FOCCheck::Report("field weakening: id against the formula", std::fabs(sensedD - formulaId), 0.02 * std::fabs(formulaId), __LINE__);
	FOCCheck::Report("field weakening: the voltage is not below the limit (0.5 percent)", std::max(0.0, -excess), 0.005, __LINE__);
	FOCCheck::Report("field weakening: the voltage is within the 2 percent margin above the limit", std::max(0.0, excess), 0.02, __LINE__);
	const double measuredDrop = ClosedLoop::resistance * sensedD;
	const double measuredExcess = std::sqrt(1.0 + (measuredDrop / limitVolts) * (measuredDrop / limitVolts)) - 1.0;
	std::printf("field weakening: stator drop %.4f V, excess of the model with the measured id %.5f\n", measuredDrop, measuredExcess);
	FOCCheck::Report("field weakening: the excess is the stator drop of the model", std::fabs(excess - measuredExcess), 0.002, __LINE__);

	return FOCCheck::Finish();
}
