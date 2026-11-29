#include "ClosedLoopHarness.h"
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>


// Scenario (d) of the closed loops: a position step across a turn with CyclicInput, the short way. The shaft starts at 0 turns and the
// position reference is 0.9 turns. The cyclic error is 0.9 - 0 = 0.9, which the position PI takes as -0.1 turns (the short way, across
// the turn at 0). The loop is the position PI (proportional gain 10 1/s, 100 Hz, CyclicInput(0, 1)) on the speed PI (500 Hz) on the
// CurrentLoop with the decoupling of the set; the plant is the sourced set (ClosedLoop::Plant), and the run is 3 s (60000 ticks).
//
// Model. The position PI sees the error e = -0.1 turns, so its response is that of a reference step of -0.1 turns in the closed loop of
// ClosedLoopHarness.h: theta(s) = -0.1 Kp Q(s) / (s (s char(s) + Kp Q(s))), with the speed loop of the nominal design. Its steady value is
// -0.1 (the speed loop has an integrator, the position integrates the speed), and its residual at 3 s is set by the slowest pole of the
// closed loop.
//
// Bounds, derived before the run:
//   (1) The model's residual at 3 s, |theta(3 s) - (-0.1)|, is at most 1e-4 turns. This is the bound the simulated final position must
//       meet, since the sampled position loop (100 Hz) adds only a delay of its own period to the continuous model, and its effect on
//       the residual is the same order as the residual itself.
//   (2) The simulated final position is within 1e-4 turns of -0.1 turns: the short way. The net travel of the shaft is therefore -0.1
//       turns (not +0.9), and the final angle taken modulo one turn is 0.9 within the same bound.
//   (3) The position reference is accepted (ResultStatus::ok), and the cyclic error is the short way (the travel's sign is checked).
//
// Run time: 60000 ticks, a few tens of milliseconds in a host Release build.


namespace {


constexpr double reference = 0.9;
constexpr double shortWay = -0.1;
constexpr double positionGain = 10.0;
constexpr std::size_t ticks = 60000;
constexpr double bound = 1.0e-4;


}


int main() {
	ClosedLoop::SpeedModel nominal;
	const ClosedLoop::SpeedGains gains = ClosedLoop::DesignSpeedGains(ClosedLoop::rotorInertia);
	nominal.inertia = ClosedLoop::rotorInertia;
	nominal.proportional = gains.proportional;
	nominal.integral = gains.integral;
	nominal.delay = ClosedLoop::speedPeriod;
	nominal.corner = ClosedLoop::currentCorner;

	const ClosedLoop::Response model = ClosedLoop::PositionStepResponse(nominal, positionGain, shortWay);
	const double endTime = static_cast<double>(ticks) * ClosedLoop::tickTime;
	const double modelResidual = std::fabs(model.At(endTime) - shortWay);
	std::printf("model: position at %.1f s is %.7f turns, residual %.3e turns (bound %.1e)\n", endTime, model.At(endTime), modelResidual,
		bound);
	FOCCheck::Report("position: the model settles to the short way within the bound", modelResidual, bound, __LINE__);

	ClosedLoop::Plant plant;
	ClosedLoop::PositionLoopOf<double> loop;
	const ResultStatus status = loop.SetPositionReference(reference);
	FOCCheck::Expect(status == ResultStatus::ok, "position: the reference 0.9 turns is accepted", __LINE__);

	for (std::size_t tick = 0; tick < ticks; tick++) {
		ClosedLoop::Tick(plant, loop);
	}

	const double finalTurns = plant.Get<Simulation::Rotor>().ThetaM() / (2.0 * ClosedLoop::pi);
	const double travel = finalTurns;
	std::printf("position: final shaft angle %.7f turns, net travel %.7f turns (short way %.1f turns)\n", finalTurns, travel, shortWay);

	FOCCheck::Report("position: the final angle is the short way, within the bound", std::fabs(finalTurns - shortWay), bound, __LINE__);
	FOCCheck::Expect(travel < 0.0, "position: the travel is backwards across the turn", __LINE__);

	return FOCCheck::Finish();
}
