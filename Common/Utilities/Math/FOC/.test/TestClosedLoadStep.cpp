#include "ClosedLoopModel.h"
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (b) of the closed loops: the speed of scenario (a), 40 rad/s from rest, with a load torque of 2 mN m opposing the rotation applied
// at 0.6 s, when the speed has settled. The load is the ConstantLoad block of the plant, so the shaft sees it in J dw/dt = Kt iq - tau. The run
// is 1.2 s (24000 ticks), and the speed is sampled every speed period (2 ms). The loop runs in double (the reference), in float and in
// IQ<24, 64>.
//
// The model is ClosedLoop::QLoop with the same torque schedule (ClosedLoopModel.h), and the bounds are those of the speed step: the terms of
// the d current, the plant's integrator and the number type, each with its l1 row sum over the earlier ticks. The load is an input of the model
// like the voltage, so it adds no term of its own. The derivatives of the envelope include the load (the speed's derivative is -tau / J at the
// load), so the bounds grow where the load acts, and the bounds are the ones the induction gives for that run.
//
// The checks, each against a bound computed before the run:
//   (1) Every sample of the speed is within its own bound of the model, at that sample. The largest bound of the run is never used for a sample.
//   (2) The dip: the lowest speed after the load is within the bounds of the model's lowest speed (the lowest speed of the model less its bound
//       and at most the lowest of the model plus its bound), and the sample of the lowest speed lies among the samples whose model value minus
//       the bound does not exceed the upper dip.
//   (3) The return: the last sample outside 1 percent of the reference (0.4 rad/s) lies between the model's last samples outside the band, with
//       the bound added to and taken from the distance (the return time of the model is printed).
//

namespace {


constexpr double reference = 40.0;
constexpr double loadTorque = 2.0e-3;
constexpr std::size_t loadTick = 12000;
constexpr std::size_t ticks = 24000;
constexpr std::size_t periodTicks = 40;
constexpr std::size_t samples = ticks / periodTicks;
constexpr double inertia = ClosedLoop::rotorInertia;


double ReferenceTurns() {
	return ClosedLoop::ElectricalTurnsPerSecond<double>(reference) * ClosedLoop::speedPeriod;
}


// The load torque of each tick: zero, then the torque from the load tick.
std::vector<double> TorqueSchedule() {
	std::vector<double> torque(ticks, 0.0);
	for (std::size_t tick = loadTick; tick < ticks; tick++) {
		torque[tick] = loadTorque;
	}
	return torque;
}


// The run on the loop of number type T, with the load applied before the load tick: the speed of each speed period, and the limits that acted.
struct LoadRun {
	std::vector<double> speeds;
	ClosedLoop::LimitTally limits;
};


template<typename T>
LoadRun RunLoadStep() {
	ClosedLoop::Plant plant;
	ClosedLoop::SpeedLoopOf<T> loop;
	const ResultStatus status = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(reference));
	FOCCheck::Expect(status == ResultStatus::ok, "load step: the reference is accepted", __LINE__);

	LoadRun run;
	run.speeds.reserve(samples);
	for (std::size_t tick = 0; tick < ticks; tick++) {
		if (tick % periodTicks == 0) {
			run.speeds.push_back(plant.Get<Simulation::Rotor>().Speed());
		}
		if (tick == loadTick) {
			plant.Get<Simulation::ConstantLoad>().SetTorque(loadTorque);
		}
		run.limits.Add(ClosedLoop::Tick(plant, loop));
	}
	return run;
}


template<typename T>
void CheckType(const char* name, const ClosedLoop::Trajectory& model, const ClosedLoop::ErrorTable& table, const ClosedLoop::DGains& dGains,
	const ClosedLoop::Arithmetic& arithmetic) {
	const LoadRun run = RunLoadStep<T>();
	const std::vector<double>& speeds = run.speeds;
	ClosedLoop::ExpectNoLimit(name, run.limits);
	const ClosedLoop::Bounds bounds = ClosedLoop::SolveBounds(table, dGains, model.envelope, arithmetic, inertia);
	const ClosedLoop::Sizes sizes = ClosedLoop::ComputeSizes(model.envelope, bounds, arithmetic, inertia);

	std::vector<double> modelSpeeds(samples);
	std::vector<double> bound(samples);
	bool allInside = true;
	double largestError = 0.0;
	std::size_t largest = 0;
	for (std::size_t sample = 0; sample < samples; sample++) {
		modelSpeeds[sample] = model.outputs[sample * periodTicks][ClosedLoop::outputSpeed];
		bound[sample] = ClosedLoop::SpeedBound(table, sizes, sample * periodTicks);
		const double error = std::fabs(speeds[sample] - modelSpeeds[sample]);
		allInside = allInside && error <= bound[sample];
		if (error > largestError) {
			largestError = error;
			largest = sample;
		}
	}
	char label[160];
	std::snprintf(label, sizeof(label), "%s load step: every sample within its own bound of the model", name);
	FOCCheck::Expect(allInside, label, __LINE__);
	std::printf("%s load step: largest error %.4e rad/s at %.4f s, bound there %.4e rad/s\n", name, largestError,
		static_cast<double>(largest) * ClosedLoop::speedPeriod, bound[largest]);

	// The dip: the lowest speed after the load. The model's dip is the lowest of its samples after the load.
	const std::size_t first = loadTick / periodTicks;
	std::size_t modelDip = first;
	std::size_t runDip = first;
	for (std::size_t sample = first; sample < samples; sample++) {
		if (modelSpeeds[sample] < modelSpeeds[modelDip]) {
			modelDip = sample;
		}
		if (speeds[sample] < speeds[runDip]) {
			runDip = sample;
		}
	}
	// The run's lowest sample is at most the model's lowest sample plus its bound, and at least the model's lowest sample less its bound.
	double upperDip = 1.0e300;
	double depthLow = 1.0e300;
	for (std::size_t sample = first; sample < samples; sample++) {
		upperDip = std::min(upperDip, modelSpeeds[sample] + bound[sample]);
		depthLow = std::min(depthLow, modelSpeeds[sample] - bound[sample]);
	}
	// The run's lowest sample lies among the samples whose model value less the bound does not exceed the upper dip.
	std::size_t earliest = samples;
	std::size_t latest = 0;
	for (std::size_t sample = first; sample < samples; sample++) {
		if (modelSpeeds[sample] - bound[sample] <= upperDip) {
			earliest = std::min(earliest, sample);
			latest = std::max(latest, sample);
		}
	}
	const double runDepth = speeds[runDip];
	std::printf("%s load step: model dip %.5f rad/s at %.4f s; run dip %.5f rad/s at %.4f s; the dip bounds are [%.5f, %.5f] rad/s and "
		"samples [%zu, %zu]\n", name, modelSpeeds[modelDip] - reference, static_cast<double>(modelDip) * ClosedLoop::speedPeriod,
		runDepth - reference, static_cast<double>(runDip) * ClosedLoop::speedPeriod, depthLow - reference, upperDip - reference, earliest,
		latest);
	std::snprintf(label, sizeof(label), "%s load step: the dip depth within the bounds of the model", name);
	FOCCheck::Expect(runDepth >= depthLow && runDepth <= upperDip, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s load step: the dip time within the bounds of the model", name);
	FOCCheck::Expect(runDip >= earliest && runDip <= latest, label, __LINE__);

	// The return: the last sample outside 1 percent of the reference, moved by the bound in both directions.
	const double band = 0.01 * reference;
	const std::vector<double> none(samples, 0.0);
	const std::size_t runReturn = ClosedLoop::LastOutside(speeds, none, reference, band, 1.0);
	const std::size_t modelReturnFar = ClosedLoop::LastOutside(modelSpeeds, bound, reference, band, 1.0);
	const std::size_t modelReturnNear = ClosedLoop::LastOutside(modelSpeeds, bound, reference, band, -1.0);
	std::printf("%s load step: the return to 1 percent: the run's last sample outside is %zu (%.4f s after the load); the model's bounds are "
		"[%zu, %zu]\n", name, runReturn, static_cast<double>(runReturn) * ClosedLoop::speedPeriod - static_cast<double>(loadTick) *
		ClosedLoop::tickTime, modelReturnNear, modelReturnFar);
	std::snprintf(label, sizeof(label), "%s load step: the return within the bound of the model", name);
	FOCCheck::Expect(runReturn >= modelReturnNear && runReturn <= modelReturnFar && runReturn + 1 < samples, label, __LINE__);
}


}


int main() {
	const std::vector<double> torque = TorqueSchedule();
	const ClosedLoop::Trajectory model = ClosedLoop::RunTrajectory(inertia, ReferenceTurns(), ticks, torque);
	const ClosedLoop::ErrorTable table = ClosedLoop::BuildErrorTable(inertia, ReferenceTurns(), ticks);
	const ClosedLoop::DGains dGains = ClosedLoop::BuildDGains();
	std::printf("model envelope: current %.5f A, speed %.4f rad/s, load %.4f N m, largest derivatives %.2f A/s and %.2f rad/s^2\n",
		model.envelope.current, model.envelope.speed, model.envelope.torque, model.envelope.currentDerivative,
		model.envelope.speedDerivative);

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

	CheckType<double>("double", model, table, dGains, exact);
	CheckType<float>("float", model, table, dGains, floatingPoint);
	CheckType<IQ<24, 64>>("IQ<24, 64>", model, table, dGains, iq);

	return FOCCheck::Finish();
}
