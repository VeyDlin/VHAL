#include "ClosedLoopHarness.h"
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (a) of the closed loops: a speed step on SpeedLoop over CurrentLoop, on the sourced maxon EC 45 flat 251601 set, with
// the decoupling of the set and the sine PWM. The plant is Simulation::PlantBuilder<double> (ClosedLoop::Plant), and the loop runs in
// double (the reference), in float and in IQ<24, 64>. The reference is 40 rad/s (mechanical) from rest, 0.4 s, 8000 ticks.
//
// Model: the continuous closed-loop speed model of ClosedLoopHarness.h (speed PI with gains from a 50 rad/s, zeta 0.7 design for the
// nominal inertia, a delay of one speed period (2 ms), the current lag of 50 Hz). Its step metrics are the overshoot, the 10 to 90
// percent rise time and the 2 percent settling time, on the speed period grid. Each metric of the simulated run is checked against the
// model's metric, within the tolerance of the uncertainty box (the delay in [T/2, 3T/2], the current corner in [0.95, 1.05] wc, and one
// grid sample for the times). These tolerances are computed from the model before the run. The run must also settle: its last sample
// outside the 2 percent band comes before the end, and the final speed is within the band.
//
// The values of the derivation (printed before the runs): the nominal overshoot and settling, and the box tolerances.
//
// Run time: 8000 ticks per number type, a few milliseconds in a host Release build.


namespace {


constexpr double reference = 40.0;
constexpr std::size_t ticks = 8000;
constexpr std::size_t periodTicks = 40;
constexpr std::size_t periods = ticks / periodTicks;


// The nominal model of the loop: the design gains of the nominal inertia, the speed delay, and the current corner.
ClosedLoop::SpeedModel NominalModel() {
	const ClosedLoop::SpeedGains gains = ClosedLoop::DesignSpeedGains(ClosedLoop::rotorInertia);
	ClosedLoop::SpeedModel model;
	model.inertia = ClosedLoop::rotorInertia;
	model.proportional = gains.proportional;
	model.integral = gains.integral;
	model.delay = ClosedLoop::speedPeriod;
	model.corner = ClosedLoop::currentCorner;
	return model;
}


// Runs the speed step on the loop of number type T and returns the rotor speed (rad/s) at each speed period, sampled before the tick.
template<typename T>
std::vector<double> RunSpeedStep() {
	ClosedLoop::Plant plant;
	ClosedLoop::SpeedLoopOf<T> loop;
	const ResultStatus status = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(reference));
	FOCCheck::Expect(status == ResultStatus::ok, "speed step: the reference is accepted", __LINE__);

	std::vector<double> speeds;
	speeds.reserve(periods);
	for (std::size_t tick = 0; tick < ticks; tick++) {
		if (tick % periodTicks == 0) {
			speeds.push_back(plant.Get<Simulation::Rotor>().Speed());
		}
		ClosedLoop::Tick(plant, loop);
	}
	return speeds;
}


// Checks the metrics of one run against the model: the overshoot, the rise and the settling, each within its tolerance, and the settling
// itself (the final speed is inside the 2 percent band, and the last sample outside it comes before the end).
void CheckRun(const char* name, const std::vector<double>& speeds, const ClosedLoop::StepMetrics& model,
	const ClosedLoop::StepTolerance& tolerance) {
	const ClosedLoop::StepMetrics sim = ClosedLoop::Measure(speeds, reference, ClosedLoop::speedPeriod);
	std::printf("%s: overshoot %.5f (model %.5f), rise %.4f s (model %.4f s), settling %.4f s (model %.4f s), final speed %.4f rad/s\n",
		name, sim.overshoot, model.overshoot, sim.rise, model.rise, sim.settling, model.settling, speeds.back());

	char label[160];
	std::snprintf(label, sizeof(label), "%s overshoot against the model", name);
	FOCCheck::Report(label, std::fabs(sim.overshoot - model.overshoot), tolerance.overshoot, __LINE__);
	std::snprintf(label, sizeof(label), "%s rise against the model", name);
	FOCCheck::Report(label, std::fabs(sim.rise - model.rise), tolerance.rise, __LINE__);
	std::snprintf(label, sizeof(label), "%s settling against the model", name);
	FOCCheck::Report(label, std::fabs(sim.settling - model.settling), tolerance.settling, __LINE__);
	std::snprintf(label, sizeof(label), "%s final speed within the 2 percent band", name);
	FOCCheck::Report(label, std::fabs(speeds.back() - reference) / reference, 0.02, __LINE__);
	std::snprintf(label, sizeof(label), "%s settles before the end", name);
	FOCCheck::Expect(sim.settled, label, __LINE__);
}


}


int main() {
	const ClosedLoop::SpeedModel nominal = NominalModel();
	const std::size_t count = periods;
	const std::vector<double> modelTrace = ClosedLoop::Trace(ClosedLoop::SpeedStepResponse(nominal, reference), count, ClosedLoop::speedPeriod);
	const ClosedLoop::StepMetrics model = ClosedLoop::Measure(modelTrace, reference, ClosedLoop::speedPeriod);
	const ClosedLoop::StepTolerance tolerance = ClosedLoop::BoxTolerance(nominal, reference, ClosedLoop::speedPeriod, count);

	const ClosedLoop::Response poles(ClosedLoop::Characteristic(nominal), { 0.0, 0.0, 0.0, 0.0 });
	std::printf("model: overshoot %.5f, rise %.4f s, settling %.4f s, largest pole real part %.3f 1/s\n", model.overshoot, model.rise,
		model.settling, poles.LargestRealPart());
	std::printf("box tolerance: overshoot %.5f, rise %.5f s, settling %.5f s (one grid sample %.5f s)\n", tolerance.overshoot,
		tolerance.rise, tolerance.settling, ClosedLoop::speedPeriod);

	CheckRun("double", RunSpeedStep<double>(), model, tolerance);
	CheckRun("float", RunSpeedStep<float>(), model, tolerance);
	CheckRun("IQ<24, 64>", RunSpeedStep<IQ<24, 64>>(), model, tolerance);

	return FOCCheck::Finish();
}
