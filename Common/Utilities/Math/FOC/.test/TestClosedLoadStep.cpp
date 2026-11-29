#include "ClosedLoopHarness.h"
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (b) of the closed loops: the speed of scenario (a), 40 rad/s from rest, with a load torque of 2 mN m opposing the rotation
// applied at 0.6 s, when the speed has settled. The load is a ConstantLoad block of the plant, so the shaft sees the torque in its
// equation J dw/dt = Kt iq - tau. The run is 1.2 s (24000 ticks), and the speed is read every speed period (2 ms).
//
// Model. The speed loop is linear, so the trace is the sum of the reference step response and the load response delayed by 0.6 s:
//   omega(t) = S(t) + L(t - 0.6 s) H(t - 0.6 s),   S: the speed step response, L: the response to a load step of 2 mN m (both of the
// nominal model of ClosedLoopHarness.h). Each is an inverse Laplace transform of a rational function, evaluated at the grid.
//
// Bounds, derived before the run:
//   (1) Pointwise. At every sample k the simulated speed is within the box tolerance at sample k: the largest distance over the corners
//       of the box (delay in [T/2, 3T/2], current corner in [0.95, 1.05] wc) from the nominal model at that sample. The check is made
//       with the largest sample distance against the largest box tolerance over the run.
//   (2) Return. The model's load deviation stays within 1 percent of the reference (0.4 rad/s) after a time t_ret, which is the last
//       grid sample of the model where that deviation is above 1 percent, plus one sample. The simulated speed must be within
//       1 percent of the reference plus the box tolerance at every sample from 0.6 s + t_ret to the end.
//
// Run time: 24000 ticks, a few milliseconds in a host Release build.


namespace {


constexpr double reference = 40.0;
constexpr double loadTorque = 2.0e-3;
constexpr std::size_t loadTick = 12000;
constexpr std::size_t ticks = 24000;
constexpr std::size_t periodTicks = 40;
constexpr std::size_t samples = ticks / periodTicks;
constexpr double loadTime = static_cast<double>(loadTick) * ClosedLoop::tickTime;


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


// The model's speed at each sample: the reference step, and the load response from its time of application.
std::vector<double> ExpectedTrace(const ClosedLoop::SpeedModel& model) {
	const ClosedLoop::Response step = ClosedLoop::SpeedStepResponse(model, reference);
	const ClosedLoop::Response load = ClosedLoop::LoadStepResponse(model, loadTorque);
	std::vector<double> trace;
	trace.reserve(samples);
	for (std::size_t index = 0; index < samples; index++) {
		const double time = static_cast<double>(index) * ClosedLoop::speedPeriod;
		double value = step.At(time);
		if (time >= loadTime) {
			value += load.At(time - loadTime);
		}
		trace.push_back(value);
	}
	return trace;
}


// The box tolerance at each sample: the largest distance from the nominal trace over the four corners.
std::vector<double> BoxAtEachSample(const ClosedLoop::SpeedModel& nominal) {
	const std::vector<double> center = ExpectedTrace(nominal);
	std::vector<double> tolerance(samples, 0.0);
	for (double delayFactor : { 0.5, 1.5 }) {
		for (double cornerFactor : { 0.95, 1.05 }) {
			ClosedLoop::SpeedModel corner = nominal;
			corner.delay = nominal.delay * delayFactor;
			corner.corner = nominal.corner * cornerFactor;
			const std::vector<double> trace = ExpectedTrace(corner);
			for (std::size_t index = 0; index < samples; index++) {
				tolerance[index] = std::max(tolerance[index], std::fabs(trace[index] - center[index]));
			}
		}
	}
	return tolerance;
}


// The speed of each speed period, with the load applied before its tick at loadTick.
std::vector<double> RunLoadStep() {
	ClosedLoop::Plant plant;
	ClosedLoop::SpeedLoopOf<double> loop;
	const ResultStatus status = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond(reference));
	FOCCheck::Expect(status == ResultStatus::ok, "load step: the reference is accepted", __LINE__);

	std::vector<double> speeds;
	speeds.reserve(samples);
	for (std::size_t tick = 0; tick < ticks; tick++) {
		if (tick % periodTicks == 0) {
			speeds.push_back(plant.Get<Simulation::Rotor>().Speed());
		}
		if (tick == loadTick) {
			plant.Get<Simulation::ConstantLoad>().SetTorque(loadTorque);
		}
		ClosedLoop::Tick(plant, loop);
	}
	return speeds;
}


}


int main() {
	const ClosedLoop::SpeedModel nominal = NominalModel();
	const std::vector<double> expected = ExpectedTrace(nominal);
	const std::vector<double> box = BoxAtEachSample(nominal);
	const std::vector<double> speeds = RunLoadStep();

	double largestBox = 0.0;
	for (double tolerance : box) {
		largestBox = std::max(largestBox, tolerance);
	}

	// The load deviation of the model, after the load: the last sample above 1 percent of the reference, plus one.
	const ClosedLoop::Response load = ClosedLoop::LoadStepResponse(nominal, loadTorque);
	std::size_t lastAbove = 0;
	double dip = 0.0;
	for (std::size_t index = 0; index < samples; index++) {
		const double time = static_cast<double>(index) * ClosedLoop::speedPeriod;
		if (time < loadTime) {
			continue;
		}
		const double deviation = load.At(time - loadTime);
		dip = std::min(dip, deviation);
		if (std::fabs(deviation) > 0.01 * reference) {
			lastAbove = index;
		}
	}
	const std::size_t returnSample = lastAbove + 1;
	const double returnTime = static_cast<double>(returnSample) * ClosedLoop::speedPeriod - loadTime;

	double largestSampleError = 0.0;
	double largestSampleBox = 0.0;
	double largestAfterReturn = 0.0;
	double largestAfterReturnBox = 0.0;
	for (std::size_t index = 0; index < samples; index++) {
		const double error = std::fabs(speeds[index] - expected[index]);
		largestSampleError = std::max(largestSampleError, error);
		largestSampleBox = std::max(largestSampleBox, box[index]);
		const double time = static_cast<double>(index) * ClosedLoop::speedPeriod;
		if (time >= loadTime + returnTime) {
			largestAfterReturn = std::max(largestAfterReturn, std::fabs(speeds[index] - reference));
			largestAfterReturnBox = std::max(largestAfterReturnBox, box[index]);
		}
	}

	// The dip of the simulated speed after the load, and the model's value and box at the sample where the dip is deepest.
	double simulatedDip = 0.0;
	std::size_t dipSample = 0;
	for (std::size_t index = loadTick / periodTicks; index < samples; index++) {
		const double deviation = speeds[index] - reference;
		if (deviation < simulatedDip) {
			simulatedDip = deviation;
			dipSample = index;
		}
	}
	std::printf("model: dip %.5f rad/s at the load, return to 1 percent of the reference after %.4f s\n", dip, returnTime);
	std::printf("load step: simulated dip %.5f rad/s, model %.5f rad/s at the same sample, box there %.5f rad/s\n", simulatedDip,
		expected[dipSample] - reference, box[dipSample]);
	std::printf("load step: largest distance from the model %.3e rad/s, box %.3e rad/s\n", largestSampleError, largestSampleBox);
	std::printf("load step: at the end %.5f rad/s from the reference\n", speeds.back() - reference);

	FOCCheck::Report("load step: speed against the model at every sample", largestSampleError, largestSampleBox, __LINE__);
	FOCCheck::Report("load step: speed back within 1 percent after the return time", largestAfterReturn,
		0.01 * reference + largestAfterReturnBox, __LINE__);
	FOCCheck::Expect(returnSample < samples, "load step: the return happens within the run", __LINE__);
	FOCCheck::Expect(largestBox < reference, "load step: the box is smaller than the reference", __LINE__);

	return FOCCheck::Finish();
}
