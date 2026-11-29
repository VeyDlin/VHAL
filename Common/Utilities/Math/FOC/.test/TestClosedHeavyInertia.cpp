#include "ClosedLoopModel.h"
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (c) of the closed loops: a heavy inertial load, the rotor inertia times 20 (27 x 10^-5 kg m^2), with the speed gains of the speed
// step, not retuned. The reference is 40 rad/s from rest, and the run is 5 s (100000 ticks, 2500 speed periods), long enough
// for the slow mode of the heavy rotor to settle: the model's settling is 2.5 s.
//
// The model, its bounds and the checks are those of ClosedLoopModel.h and the speed step (TestClosedSpeedStep.cpp): each period sample of the
// speed is within its bound of the model, in double, float and IQ<24, 64>, and the overshoot, the rise and the settling are within the bounds of
// the model's crossings. The bound of a sample is the sum of the terms of the speed step with the heavy inertia in the model (the d current
// terms, the integrator, and the number type), and the induction of the bounds is the same.
//
// Stability. The model is stable when its response to a disturbance decays, so the check takes the response of the speed to a unit speed
// disturbance at the second period, and requires that its size at 4 s is below 5 percent of its size at 1 s. The model's own settling is
// checked against the run (the run settles before the end).
//
// The settling ratio of the nominal and the heavy rotor is not checked separately: both runs are checked pointwise against the model with
// their bounds, so their settling times are bounded by the same model, and the ratio of two bounded values adds no check of its own.
//

namespace {


constexpr double reference = 40.0;
constexpr std::size_t periodTicks = 40;
constexpr std::size_t ticks = 100000;
constexpr std::size_t samples = ticks / periodTicks;
constexpr double inertia = 20.0 * ClosedLoop::rotorInertia;


// The reference in electrical turns per speed period, as the loop takes it.
double ReferenceTurns() {
	return ClosedLoop::ElectricalTurnsPerSecond<double>(reference) * ClosedLoop::speedPeriod;
}


// The run of the step on the plant and the loop of the type given: the speed of each speed period, sampled before the tick, and the limits
// that acted.
struct StepRun {
	std::vector<double> speeds;
	ClosedLoop::LimitTally limits;
};


template<typename PlantType, typename T>
StepRun RunStep() {
	PlantType plant;
	ClosedLoop::SpeedLoopOf<T> loop;
	const ResultStatus status = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(reference));
	FOCCheck::Expect(status == ResultStatus::ok, "heavy inertia: the reference is accepted", __LINE__);

	StepRun run;
	run.speeds.reserve(samples);
	for (std::size_t tick = 0; tick < ticks; tick++) {
		if (tick % periodTicks == 0) {
			run.speeds.push_back(plant.template Get<Simulation::Rotor>().Speed());
		}
		run.limits.Add(ClosedLoop::Tick(plant, loop));
	}
	return run;
}


template<typename T>
void CheckType(const char* name, const ClosedLoop::Trajectory& model, const ClosedLoop::ErrorTable& table, const ClosedLoop::DGains& dGains,
	const ClosedLoop::Arithmetic& arithmetic) {
	const StepRun run = RunStep<ClosedLoop::HeavyPlant, T>();
	ClosedLoop::ExpectNoLimit(name, run.limits);
	ClosedLoop::CheckSpeedAgainstModel(name, run.speeds, model, table, dGains, arithmetic, inertia, reference, periodTicks,
		ClosedLoop::speedPeriod);
}


// The response of the model's speed to a unit disturbance of the speed at the second period, at the tick given.
double ResponseAt(std::size_t tick) {
	ClosedLoop::QLoop nominal(inertia, ReferenceTurns());
	ClosedLoop::QLoop disturbed(inertia, ReferenceTurns());
	const ClosedLoop::Disturbance none{};
	ClosedLoop::Disturbance kick{};
	kick[ClosedLoop::channelPlantSpeed] = 1.0;
	for (std::size_t step = 0; step < tick; step++) {
		nominal.Step(0.0, none);
		disturbed.Step(0.0, step == periodTicks ? kick : none);
	}
	return disturbed.Snapshot()[ClosedLoop::outputSpeed] - nominal.Snapshot()[ClosedLoop::outputSpeed];
}


}


int main() {
	const ClosedLoop::Trajectory model = ClosedLoop::RunTrajectory(inertia, ReferenceTurns(), ticks, {});
	const ClosedLoop::ErrorTable table = ClosedLoop::BuildErrorTable(inertia, ReferenceTurns(), ticks);
	const ClosedLoop::DGains dGains = ClosedLoop::BuildDGains();
	std::printf("model envelope: current %.5f A, speed %.4f rad/s, voltage %.5f per unit, largest derivatives %.2f A/s and %.2f rad/s^2\n",
		model.envelope.current, model.envelope.speed, model.envelope.voltage, model.envelope.currentDerivative,
		model.envelope.speedDerivative);

	const double oneSecond = ResponseAt(static_cast<std::size_t>(1.0 / ClosedLoop::tickTime));
	const double fourSeconds = ResponseAt(static_cast<std::size_t>(4.0 / ClosedLoop::tickTime));
	std::printf("stability: the speed's response to a disturbance is %.4e at 1 s and %.4e at 4 s\n", oneSecond, fourSeconds);
	FOCCheck::Expect(std::fabs(fourSeconds) <= 0.05 * std::fabs(oneSecond), "heavy inertia: the model's response decays", __LINE__);

	ClosedLoop::Arithmetic exact;
	exact.relative = true;
	exact.roundoff = std::ldexp(1.0, -53);
	exact.angleTurns = std::ldexp(1.0, -50);
	exact.referenceTurns = std::ldexp(1.0, -53) * ReferenceTurns();

	ClosedLoop::Arithmetic floatingPoint;
	floatingPoint.relative = true;
	floatingPoint.roundoff = std::ldexp(1.0, -24);
	floatingPoint.angleTurns = std::ldexp(1.0, -21);
	floatingPoint.referenceTurns = std::ldexp(1.0, -24) * ReferenceTurns();

	ClosedLoop::Arithmetic iq;
	iq.relative = false;
	iq.roundoff = std::ldexp(1.0, -25);
	iq.angleTurns = std::ldexp(1.0, -22);
	iq.referenceTurns = std::ldexp(1.0, -24);

	CheckType<double>("heavy double", model, table, dGains, exact);
	CheckType<float>("heavy float", model, table, dGains, floatingPoint);
	CheckType<IQ<24, 64>>("heavy IQ<24, 64>", model, table, dGains, iq);

	return FOCCheck::Finish();
}
