#include "ClosedLoopHarness.h"
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (c) of the closed loops: a heavy inertial load, the rotor inertia times 20 (27 x 10^-5 kg m^2), with the speed PI of the
// nominal design (the gains are not retuned). The reference is 40 rad/s from rest, and the run is 5 s (250000 ticks), long enough for
// the slow mode of the heavy rotor to settle in the model.
//
// Model. With J' = 20 J and the same gains, the characteristic polynomial of ClosedLoopHarness.h has a dominant pair near
// wn = wn_nominal / sqrt(20) = 11 rad/s with damping zeta / sqrt(20) = 0.16. The model is stable when every root has a negative real
// part; this is checked from the roots before the run (the bound is 0: the largest real part must be negative). The step metrics (the
// overshoot, the 10 to 90 percent rise and the 2 percent settling time) of the model are compared with the simulated ones, each within the
// box tolerance of ClosedLoopHarness.h (the delay in [T/2, 3T/2] and the current corner in [0.95, 1.05] wc), and one grid sample for
// the times. The settling must occur before the end, and the final speed must be inside the 2 percent band.
//
// The scaling check: the settling time of the heavy rotor against the nominal one, both from the model and from the run. The two ratios
// must agree within the same tolerance, which tests the claim that the slow mode scales with the inertia.
//
// Run time: 250000 ticks, about a second in a host Release build.


namespace {


constexpr double reference = 40.0;
constexpr std::size_t periodTicks = 40;
constexpr std::size_t samples = 2500;
constexpr std::size_t ticks = samples * periodTicks;


ClosedLoop::SpeedModel ModelOf(double inertia) {
	const ClosedLoop::SpeedGains gains = ClosedLoop::DesignSpeedGains(ClosedLoop::rotorInertia);
	ClosedLoop::SpeedModel model;
	model.inertia = inertia;
	model.proportional = gains.proportional;
	model.integral = gains.integral;
	model.delay = ClosedLoop::speedPeriod;
	model.corner = ClosedLoop::currentCorner;
	return model;
}


// The speed of each speed period of the step on the plant of the type PlantType (the nominal or the heavy rotor).
template<typename PlantType>
std::vector<double> RunStep(const char* name) {
	PlantType plant;
	ClosedLoop::SpeedLoopOf<double> loop;
	const ResultStatus status = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond(reference));
	FOCCheck::Expect(status == ResultStatus::ok, name, __LINE__);

	std::vector<double> speeds;
	speeds.reserve(samples);
	for (std::size_t tick = 0; tick < ticks; tick++) {
		if (tick % periodTicks == 0) {
			speeds.push_back(plant.template Get<Simulation::Rotor>().Speed());
		}
		ClosedLoop::Tick(plant, loop);
	}
	return speeds;
}


}


int main() {
	const ClosedLoop::SpeedModel heavy = ModelOf(20.0 * ClosedLoop::rotorInertia);
	const ClosedLoop::SpeedModel nominal = ModelOf(ClosedLoop::rotorInertia);
	const double sampleTime = ClosedLoop::speedPeriod;

	// Stability: the poles of the closed loop (the roots of the characteristic polynomial) are in the left half plane.
	const ClosedLoop::Response heavyPoles(ClosedLoop::Characteristic(heavy), { 0.0, 0.0, 0.0, 0.0 });
	std::printf("heavy model: largest pole real part %.4f 1/s\n", heavyPoles.LargestRealPart());
	FOCCheck::Expect(heavyPoles.LargestRealPart() < 0.0, "heavy inertia: the model is stable", __LINE__);

	const ClosedLoop::StepMetrics model = ClosedLoop::Measure(
		ClosedLoop::Trace(ClosedLoop::SpeedStepResponse(heavy, reference), samples, sampleTime), reference, sampleTime);
	const ClosedLoop::StepTolerance tolerance = ClosedLoop::BoxTolerance(heavy, reference, sampleTime, samples);
	const ClosedLoop::StepMetrics nominalModel = ClosedLoop::Measure(
		ClosedLoop::Trace(ClosedLoop::SpeedStepResponse(nominal, reference), samples, sampleTime), reference, sampleTime);
	std::printf("heavy model: overshoot %.5f, rise %.4f s, settling %.4f s (nominal settling %.4f s)\n", model.overshoot, model.rise,
		model.settling, nominalModel.settling);
	std::printf("heavy box tolerance: overshoot %.5f, rise %.5f s, settling %.5f s\n", tolerance.overshoot, tolerance.rise,
		tolerance.settling);

	const std::vector<double> speeds = RunStep<ClosedLoop::HeavyPlant>("heavy inertia: the reference is accepted");
	const ClosedLoop::StepMetrics sim = ClosedLoop::Measure(speeds, reference, sampleTime);
	std::printf("heavy sim: overshoot %.5f (model %.5f), rise %.4f s (model %.4f s), settling %.4f s (model %.4f s), final %.4f rad/s\n",
		sim.overshoot, model.overshoot, sim.rise, model.rise, sim.settling, model.settling, speeds.back());

	FOCCheck::Report("heavy inertia overshoot against the model", std::fabs(sim.overshoot - model.overshoot), tolerance.overshoot, __LINE__);
	FOCCheck::Report("heavy inertia rise against the model", std::fabs(sim.rise - model.rise), tolerance.rise, __LINE__);
	FOCCheck::Report("heavy inertia settling against the model", std::fabs(sim.settling - model.settling), tolerance.settling, __LINE__);
	FOCCheck::Expect(sim.settled, "heavy inertia: settles before the end", __LINE__);
	FOCCheck::Report("heavy inertia final speed within the 2 percent band", std::fabs(speeds.back() - reference) / reference, 0.02, __LINE__);

	// The scaling of the settling time: the ratio of the heavy to the nominal settling, from the runs and from the models. The bound of the
	// ratio is the first-order propagation of the two settling tolerances: |da / b| + |a| |db| / b^2, with a and b the model values.
	const std::vector<double> nominalSpeeds = RunStep<ClosedLoop::Plant>("nominal inertia: the reference is accepted");
	const ClosedLoop::StepMetrics nominalSim = ClosedLoop::Measure(nominalSpeeds, reference, sampleTime);
	const ClosedLoop::StepTolerance nominalTolerance = ClosedLoop::BoxTolerance(nominal, reference, sampleTime, samples);
	const double modelRatio = model.settling / nominalModel.settling;
	const double simRatio = sim.settling / nominalSim.settling;
	const double ratioBound = tolerance.settling / nominalModel.settling
		+ model.settling * nominalTolerance.settling / (nominalModel.settling * nominalModel.settling);
	std::printf("scaling: nominal settling sim %.4f s, model %.4f s; settling ratio sim %.4f, model %.4f, bound %.4f\n",
		nominalSim.settling, nominalModel.settling, simRatio, modelRatio, ratioBound);
	FOCCheck::Report("heavy inertia settling ratio against the model", std::fabs(simRatio - modelRatio), ratioBound, __LINE__);

	return FOCCheck::Finish();
}
