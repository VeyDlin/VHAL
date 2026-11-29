#include "ClosedLoopHarness.h"
#include <cmath>
#include <cstdio>
#include <vector>


// Scenario (b) of the closed loops: the speed of scenario (a), 40 rad/s from rest, with a load torque of 2 mN m opposing the rotation
// applied at 0.6 s, when the speed has settled. The load is a ConstantLoad block of the plant, so the shaft sees the torque in its
// equation J dw/dt = Kt iq - tau. The run is 1.2 s (24000 ticks), and the speed is read every speed period (2 ms). The loop runs in
// double (the reference), in float and in IQ<24, 64>.
//
// Model. The speed loop is linear, so the trace is the sum of the reference step response and the load response delayed by 0.6 s:
//   omega(t) = S(t) + L(t - 0.6 s) H(t - 0.6 s),   S: the speed step response, L: the response to a load step of 2 mN m (both of the
// nominal model of ClosedLoopHarness.h). Each is an inverse Laplace transform of a rational function, evaluated at the grid.
//
// Bounds, derived before the run:
//   (1) Pointwise, double. At every sample k the simulated speed is within the box tolerance at sample k: the largest distance over the
//       corners of the box (delay in [T/2, 3T/2], current corner in [0.95, 1.05] wc) from the nominal model at that sample. The check is
//       made with the largest sample distance against the largest box tolerance over the run.
//   (2) Return. The model's load deviation stays within 1 percent of the reference (0.4 rad/s) after a time t_ret, which is the last
//       grid sample of the model where that deviation is above 1 percent, plus one sample. The simulated speed must be within 1 percent
//       of the reference plus the box tolerance at every sample from 0.6 s + t_ret to the end.
//   (3) Float and IQ<24, 64>. The bound of (1) plus the number type's error, E_T, which is the sum of four terms, each a bound on a
//       sustained or propagated error of the loop's inputs and outputs:
//       (a) the speed measurement. The speed of a period is the sum of the wrapped angle changes over its 40 ticks, which telescopes to
//           the difference of the two end angles. Each end angle carries the rounding of the mechanical angle (float: half an ulp of
//           [4, 8) turns, 2^-22, times the 8 pole pairs, plus the rounding of the product in [4, 8), 2^-22, so 9 2^-22 turns; IQ: half
//           an LSB of Q24, 2^-25, times 8, which is exact, so 2^-22 turns). A period's measured speed is off by at most 2 delta turns,
//           which is 2 delta K_c rad/s with K_c = 2 pi 500 Hz / 8 rad/s per turn per period. The error reaches the speed through the
//           complementary sensitivity T(s) = Q(s) / char(s) of the model: its peak M_T = max over w of |T(jw)| (computed from the model
//           on a grid of 4000 points from 0.01 to 10^5 rad/s), so the term is M_T 2 delta K_c.
//       (b) the reference. The speed reference is converted to turns per period and truncated to the type's resolution: one LSB of Q24
//           (2^-24 turns per period, times K_c), which is also the float rounding of 1.58 turns per period, at most 2^-24 (float).
//       (c) the current and the duty. A current of the loop is rounded to half an LSB (2^-25 per unit, times 10 A), and a duty to half an
//           LSB (2^-25 of the bus). The duty error is a voltage error of 2^-25 Vbus = 0.7 uV, which a sustained voltage of that size
//           over R = 0.515 ohm gives as a current of 1.4 uA. The current error gives a torque error Kt delta i, whose speed effect is the
//           load response's peak per unit torque (the largest deviation of L over the run divided by its torque) times Kt delta i.
//       (d) the gains. The current proportional gain (0.037 per unit) is stored with an error of at most 2^-25 in IQ<24>, a relative
//           error of 2^-25 / 0.037 = 8e-7; the term takes 1e-6 relative of the reference speed for every gain of the loop.
//       The bound is then box + E_T, with E_T the sum (a) + (b) + (c) + (d). The derivation is a bound on each term, not a measured
//       quantity: the terms are computed in the code before the run and printed next to the measured error. The float and IQ runs
//       check the pointwise bound only; the return of (2) is checked in double.
//
// Run time: 24000 ticks per number type, a few milliseconds in a host Release build.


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


// The peak of the complementary sensitivity T(s) = Q(s) / char(s) on the imaginary axis, over a logarithmic grid.
double PeakSensitivity(const ClosedLoop::SpeedModel& model) {
	const ClosedLoop::ModelPolynomials poly = ClosedLoop::Polynomials(model);
	const double c2 = model.inertia + poly.q2;
	const double c3 = model.inertia * poly.p1;
	const double c4 = model.inertia * poly.p2;
	double peak = 0.0;
	for (std::size_t index = 0; index <= 4000; index++) {
		const double omega = std::pow(10.0, -2.0 + 7.0 * static_cast<double>(index) / 4000.0);
		const ClosedLoop::Complex s(0.0, omega);
		const ClosedLoop::Complex numerator = poly.q0 + poly.q1 * s + poly.q2 * s * s;
		const ClosedLoop::Complex denominator = poly.q0 + poly.q1 * s + c2 * s * s + c3 * s * s * s + c4 * s * s * s * s;
		peak = std::max(peak, std::abs(numerator / denominator));
	}
	return peak;
}


// The rounding of a number type that enters the loop, in the units named by each field (the header, (3)).
struct NumberError {
	double angle = 0.0;     // turns, per end angle of a tick (a mechanical rounding times the pole pairs, and the product)
	double reference = 0.0; // turns per period
	double duty = 0.0;      // per unit of the bus
};


template<typename T>
NumberError ErrorOf() {
	NumberError error;
	error.reference = std::ldexp(1.0, -24);
	error.duty = std::ldexp(1.0, -25);
	if constexpr (IQType<T>) {
		error.angle = std::ldexp(1.0, -22);
	} else {
		error.angle = 9.0 * std::ldexp(1.0, -22);
	}
	return error;
}


// The speed of each speed period with the load applied before its tick at loadTick, on the loop of number type T.
template<typename T>
std::vector<double> RunLoadStep() {
	ClosedLoop::Plant plant;
	ClosedLoop::SpeedLoopOf<T> loop;
	const ResultStatus status = loop.SetSpeedReference(ClosedLoop::ElectricalTurnsPerSecond<T>(reference));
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


// The derived number-type term E_T of the pointwise bound (the header, (3)), in rad/s.
template<typename T>
double NumberTypeTerm(double sensitivity, double loadPeak) {
	const double speedPerTurn = 2.0 * ClosedLoop::pi * ClosedLoop::speedRate / static_cast<double>(ClosedLoop::polePairs);
	const NumberError error = ErrorOf<T>();
	const double measurement = sensitivity * 2.0 * error.angle * speedPerTurn;
	const double reference = error.reference * speedPerTurn;
	const double current = std::ldexp(1.0, -25) * ClosedLoop::currentBase + error.duty * ClosedLoop::busVolts / ClosedLoop::resistance;
	const double torque = loadPeak * ClosedLoop::torqueGain * current;
	const double gains = 1.0e-6 * reference;
	return measurement + reference + torque + gains;
}


// Checks the speed of the run on the loop of number type T against the expected trace, within the box plus the number-type term.
template<typename T>
void CheckType(const char* name, const std::vector<double>& expected, double largestBox, double sensitivity, double loadPeak) {
	const std::vector<double> speeds = RunLoadStep<T>();
	double largestSampleError = 0.0;
	for (std::size_t index = 0; index < samples; index++) {
		largestSampleError = std::max(largestSampleError, std::fabs(speeds[index] - expected[index]));
	}
	const double extra = NumberTypeTerm<T>(sensitivity, loadPeak);
	std::printf("%s: largest distance from the model %.4e rad/s, box %.4e rad/s, number-type term %.4e rad/s\n", name,
		largestSampleError, largestBox, extra);
	char label[160];
	std::snprintf(label, sizeof(label), "%s load step: speed against the model at every sample", name);
	FOCCheck::Report(label, largestSampleError, largestBox + extra, __LINE__);
}


}


int main() {
	const ClosedLoop::SpeedModel nominal = NominalModel();
	const std::vector<double> expected = ExpectedTrace(nominal);
	const std::vector<double> box = BoxAtEachSample(nominal);
	double largestBox = 0.0;
	for (double tolerance : box) {
		largestBox = std::max(largestBox, tolerance);
	}
	const double sensitivity = PeakSensitivity(nominal);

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
	const double loadPeak = std::fabs(dip) / loadTorque;
	const std::size_t returnSample = lastAbove + 1;
	const double returnTime = static_cast<double>(returnSample) * ClosedLoop::speedPeriod - loadTime;

	std::printf("model: sensitivity peak %.4f, dip %.5f rad/s at the load, return to 1 percent of the reference after %.4f s\n",
		sensitivity, dip, returnTime);

	// The double run, with the return check of (2) and the dip of the trace.
	const std::vector<double> speeds = RunLoadStep<double>();
	double simulatedDip = 0.0;
	std::size_t dipSample = 0;
	for (std::size_t index = loadTick / periodTicks; index < samples; index++) {
		const double deviation = speeds[index] - reference;
		if (deviation < simulatedDip) {
			simulatedDip = deviation;
			dipSample = index;
		}
	}
	std::printf("double load step: simulated dip %.5f rad/s, model %.5f rad/s at the same sample, box there %.5f rad/s\n", simulatedDip,
		expected[dipSample] - reference, box[dipSample]);

	double largestSampleError = 0.0;
	double largestAfterReturn = 0.0;
	double largestAfterReturnBox = 0.0;
	for (std::size_t index = 0; index < samples; index++) {
		largestSampleError = std::max(largestSampleError, std::fabs(speeds[index] - expected[index]));
		const double time = static_cast<double>(index) * ClosedLoop::speedPeriod;
		if (time >= loadTime + returnTime) {
			largestAfterReturn = std::max(largestAfterReturn, std::fabs(speeds[index] - reference));
			largestAfterReturnBox = std::max(largestAfterReturnBox, box[index]);
		}
	}
	FOCCheck::Report("double load step: speed against the model at every sample", largestSampleError, largestBox, __LINE__);
	FOCCheck::Report("double load step: speed back within 1 percent after the return time", largestAfterReturn,
		0.01 * reference + largestAfterReturnBox, __LINE__);
	FOCCheck::Expect(returnSample < samples, "double load step: the return happens within the run", __LINE__);

	CheckType<float>("float", expected, largestBox, sensitivity, loadPeak);
	CheckType<IQ<24, 64>>("IQ<24, 64>", expected, largestBox, sensitivity, loadPeak);

	return FOCCheck::Finish();
}
