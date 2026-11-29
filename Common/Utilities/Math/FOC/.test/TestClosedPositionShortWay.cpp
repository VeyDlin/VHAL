#include "ClosedLoopModel.h"
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (d) of the closed loops: a position step across the turn with CyclicInput, the short way. The shaft starts at 0 turns and the
// position reference is 0.9 turns. The cyclic error is 0.9 - 0 = 0.9, which the position loop takes as -0.1 turns: the short way, across the
// turn at 0. The loop is the position loop (a proportional gain of 10 1/s at 100 Hz, CyclicInput(0, 1), output limits of 5 turns per second) on
// the speed loop (500 Hz) on the current loop with the decoupling of the set. The plant is ClosedLoop::Plant (double), and the run is 1 s
// (20000 ticks, 100 position periods).
//
// The model is ClosedLoop::QLoop with the position loop (QPosition) in double. It has no integrator in the position loop, so the position's
// only memory is the held speed reference, which the model carries as the speed loop's reference. Its terms and bounds are those of the speed
// step (ClosedLoopModel.h): the d current, the plant's integrator, and the rounding, which is zero in double, with the position error and the
// speed reference of the position loop as channels of their own. The table is built over the common period of the two loops (200 ticks).
//
// The checks, each against a bound derived before the run:
//   (1) Every tick: the shaft angle is within its own bound of the model's shaft angle, and the speed is within its own bound of the model's
//       speed. The whole trajectory is checked, tick by tick, and the largest error with its bound is printed.
//   (2) The short way: the run never goes to the long way, that is its shaft angle never exceeds the model's largest angle (0 turns) plus the
//       bound of its tick, and the model's angle stays at or below zero.
//   (3) The final error: the shaft angle at the last tick is within the model's residual (its final angle less -0.1 turns, in absolute value)
//       plus the bound of that tick, in turns.
//

namespace {


constexpr double reference = 0.9;
constexpr double shortWay = -0.1;
constexpr std::size_t ticks = 20000;
constexpr double inertia = ClosedLoop::rotorInertia;
constexpr std::uint32_t positionRatio = 200;
constexpr double positionGain = 10.0;
constexpr double positionLimit = 5.0;


ClosedLoop::QPosition PositionOfModel() {
	ClosedLoop::QPosition position;
	position.enabled = true;
	position.gain = positionGain;
	position.ratio = positionRatio;
	position.reference = reference;
	position.limit = positionLimit;
	return position;
}


}


int main() {
	const ClosedLoop::QPosition position = PositionOfModel();
	const std::vector<double> noTorque{};
	const ClosedLoop::Trajectory model = ClosedLoop::RunTrajectory(inertia, 0.0, ticks, noTorque, position);
	const ClosedLoop::ErrorTable table = ClosedLoop::BuildErrorTable(inertia, 0.0, ticks, positionRatio, position);
	const ClosedLoop::DGains dGains = ClosedLoop::BuildDGains();

	ClosedLoop::Arithmetic exact;
	exact.relative = true;
	exact.roundoff = std::ldexp(1.0, -53);
	exact.angleTurns = std::ldexp(1.0, -50);
	exact.referenceTurns = 0.0;
	const ClosedLoop::Bounds bounds = ClosedLoop::SolveBounds(table, dGains, model.envelope, exact, inertia);
	const ClosedLoop::Sizes sizes = ClosedLoop::ComputeSizes(model.envelope, bounds, exact, inertia);
	std::printf("model envelope: speed %.4f rad/s, speed reference %.6f electrical turns per period, largest derivatives %.2f A/s and "
		"%.2f rad/s^2\n", model.envelope.speed, model.envelope.speedReference, model.envelope.currentDerivative,
		model.envelope.speedDerivative);
	std::printf("bounds: current %.4e A, speed %.4e rad/s, voltage %.4e per unit, d current %.4e A\n", bounds.current, bounds.speed,
		bounds.voltage, bounds.dCurrent);

	ClosedLoop::Plant plant;
	ClosedLoop::PositionLoopOf<double> loop;
	const ResultStatus status = loop.SetPositionReference(reference);
	FOCCheck::Expect(status == ResultStatus::ok, "position: the reference 0.9 turns is accepted", __LINE__);

	double largestAngleError = 0.0;
	double largestAngleBound = 0.0;
	std::size_t largestAngleTick = 0;
	double largestSpeedError = 0.0;
	double largestSpeedBound = 0.0;
	std::size_t largestSpeedTick = 0;
	bool angleInside = true;
	bool speedInside = true;
	bool shortWayHolds = true;
	double largestAngle = -1.0e300;
	double modelLargest = -1.0e300;
	double modelSmallest = 1.0e300;
	ClosedLoop::LimitTally limits;
	for (std::size_t tick = 0; tick < ticks; tick++) {
		const double angle = plant.Get<Simulation::Rotor>().ThetaM();
		const double speed = plant.Get<Simulation::Rotor>().Speed();
		const ClosedLoop::Outputs& expected = model.outputs[tick];
		const double angleBound = ClosedLoop::AngleBound(table, sizes, tick);
		const double speedBound = ClosedLoop::SpeedBound(table, sizes, tick);
		const double angleError = std::fabs(angle - expected[ClosedLoop::outputAngle]);
		const double speedError = std::fabs(speed - expected[ClosedLoop::outputSpeed]);
		angleInside = angleInside && angleError <= angleBound;
		speedInside = speedInside && speedError <= speedBound;
		if (angleError > largestAngleError) {
			largestAngleError = angleError;
			largestAngleBound = angleBound;
			largestAngleTick = tick;
		}
		if (speedError > largestSpeedError) {
			largestSpeedError = speedError;
			largestSpeedBound = speedBound;
			largestSpeedTick = tick;
		}
		shortWayHolds = shortWayHolds && angle - angleBound <= 0.0;
		largestAngle = std::max(largestAngle, angle);
		modelLargest = std::max(modelLargest, expected[ClosedLoop::outputAngle]);
		modelSmallest = std::min(modelSmallest, expected[ClosedLoop::outputAngle]);
		limits.Add(ClosedLoop::Tick(plant, loop));
	}
	ClosedLoop::ExpectNoLimit("position", limits);

	const double finalAngle = plant.Get<Simulation::Rotor>().ThetaM() / (2.0 * ClosedLoop::pi);
	const double finalBound = ClosedLoop::AngleBound(table, sizes, ticks - 1) / (2.0 * ClosedLoop::pi);
	const double modelFinal = model.outputs[ticks - 1][ClosedLoop::outputAngle] / (2.0 * ClosedLoop::pi);
	std::printf("model: angle from %.6f to %.6f turns, final %.9f turns (residual %.3e turns)\n", modelSmallest / (2.0 * ClosedLoop::pi),
		modelLargest / (2.0 * ClosedLoop::pi), modelFinal, std::fabs(modelFinal - shortWay));
	std::printf("run: largest angle %.6f turns, final %.9f turns\n", largestAngle / (2.0 * ClosedLoop::pi), finalAngle);
	std::printf("largest error: angle %.4e rad at tick %zu (bound %.4e rad); speed %.4e rad/s at tick %zu (bound %.4e rad/s)\n",
		largestAngleError, largestAngleTick, largestAngleBound, largestSpeedError, largestSpeedTick, largestSpeedBound);
	std::printf("final: error %.4e turns, bound %.4e turns\n", std::fabs(finalAngle - shortWay), finalBound);

	FOCCheck::Expect(angleInside, "position: every tick of the shaft angle within its bound of the model", __LINE__);
	FOCCheck::Expect(speedInside, "position: every tick of the speed within its bound of the model", __LINE__);
	FOCCheck::Expect(shortWayHolds, "position: the travel never goes the long way (the angle stays below the bound of zero)", __LINE__);
	FOCCheck::Expect(modelLargest <= 0.0, "position: the model's travel stays in the short direction (no angle above zero)", __LINE__);
	FOCCheck::Report("position: the final angle is -0.1 turns within the model's residual and its bound", std::fabs(finalAngle - shortWay),
		std::fabs(modelFinal - shortWay) + finalBound, __LINE__);
	FOCCheck::Expect(finalAngle < 0.0, "position: the travel is backwards across the turn", __LINE__);

	return FOCCheck::Finish();
}
