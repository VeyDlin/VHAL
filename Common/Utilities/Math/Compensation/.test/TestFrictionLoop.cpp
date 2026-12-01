#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <type_traits>


// The speed reversal of a rotor with Coulomb and viscous friction, under a PI speed loop, with and without the friction compensation as
// a feedforward. The plant is the existing rotor with its torque input, and its friction is the rotor's own equation:
// J dw/dt = tau - b w - c sign(w), with J = 0.01 kg m^2, b = 0.02 N m s/rad and c = 0.05 N m. The loop is a PI on the speed error,
// kp = 0.05 N m s/rad and ki = 0.5 N m/rad, which is stable (the characteristic polynomial s^2 + 7 s + 50 has its roots in the left half
// plane). The reference is +10 rad/s for three seconds and then -10 rad/s, so the friction changes sign at the reversal.
//
// The compensation is the friction block of Compensation::Friction with the same Coulomb and viscous torques: the viscous coefficient in
// N m per turn/s is b times 2 pi. The block takes the speed in turns per second, and the test converts the rotor's rad/s at its boundary.
//
// The check of the closed loop is against the same loop on a frictionless rotor. With the compensation the friction is cancelled at each
// tick, so the compensated loop must follow the frictionless loop, and without it the two must differ.
//
// Checks, with their status stated.
// 1. Bound, derived before the run. The residual of the compensation against the plant's friction, at every tick and both signs. With
//    no band, the compensation's sign is the plant's sign, including zero, so the residual is the float rounding of the viscous and
//    Coulomb terms: the speed is at most 10 rad/s = 1.6 turns/s and the viscous term at most 0.2 N m, each with a relative rounding of
//    2^-24 (6e-8), and the coefficient 0.02 x 2 pi rounds once more. The total is at most about 6e-8 N m, and the check allows 1e-6 N m.
// 2. Requirement, not a derived bound. The compensation is sampled once per tick at the tick's speed, while the plant's friction follows
//    the speed within the tick: the mismatch torque is at most 0.1 N m, in the crossing ticks only, against the uncompensated friction of
//    0.1 N m over the reversal. From that the check asks that the compensated loop's distance from the frictionless loop is at most 25 %
//    of the uncompensated loop's distance, so that the compensation removes at least 75 % of the friction-induced distance at reversal.
//    The 0.25 ratio is a stated requirement invariant of this test. It is not derived from the equations: a closed-loop derivation of the
//    distance is outside the scope of this test, and the ratio is never presented as a bound.
// 3. Presence check, not a bound. The friction changes the speed of the uncompensated loop by at least 1e-2 rad/s from the frictionless
//    loop, so that the comparison of checks 2 has a difference to measure. It is not an estimate of the size.
namespace {


constexpr double pi = 3.14159265358979323846;
constexpr double tickSeconds = 0.001;
constexpr double kp = 0.05;
constexpr double ki = 0.5;
constexpr double residualBound = 1.0e-6;
constexpr double matchRatio = 0.25;
constexpr double presenceBound = 1.0e-2;
constexpr int ticks = 6000;
constexpr int reversalTick = 3000;


using Rough = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Rotor>()
			.Inertia(0.01)
			.Viscous(0.02)
			.Coulomb(0.05)
		.Add<Simulation::TorqueSource>()
			.Command(0.0)
		.Substeps(10);
}>;


using Ideal = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Rotor>()
			.Inertia(0.01)
		.Add<Simulation::TorqueSource>()
			.Command(0.0)
		.Substeps(10);
}>;


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(0.05f)
		.Viscous(0.12566371f);
}>;


using Trace = std::array<double, ticks>;


// The plant's friction torque at a speed in rad/s, N m, in double: b w + c sign(w).
double PlantFriction(double speed) {
	const double sign = speed > 0.0 ? 1.0 : (speed < 0.0 ? -1.0 : 0.0);

	return 0.02 * speed + 0.05 * sign;
}


// Runs the loop and records the speed of each tick in the trace. The largest residual of the compensation is returned; it is zero
// without the compensation.
template<typename Plant>
double Run(bool compensate, Trace& speeds) {
	Plant loop;
	Friction friction;
	double errorIntegral = 0.0;
	double residual = 0.0;

	for (int tick = 0; tick < ticks; ++tick) {
		const double speed = loop.template Get<Simulation::Rotor>().Speed();
		const double reference = tick < reversalTick ? 10.0 : -10.0;
		const double error = reference - speed;

		errorIntegral += error * tickSeconds;

		const double feedback = kp * error + ki * errorIntegral;
		double compensation = 0.0;

		if (compensate) {
			const float turnsPerSecond = static_cast<float>(speed / (2.0 * pi));

			compensation = static_cast<double>(friction.Compensate(turnsPerSecond));
		}

		if constexpr (std::is_same_v<Plant, Rough>) {
			const double plantFriction = PlantFriction(speed);
			const double difference = std::fabs(compensation - plantFriction);

			if (compensate && difference > residual) {
				residual = difference;
			}
		}

		speeds[static_cast<std::size_t>(tick)] = speed;
		loop.template Get<Simulation::TorqueSource>().SetCommand(feedback + compensation);
		loop.Advance(tickSeconds);
	}

	return residual;
}


// The largest difference of two traces.
double LargestDifference(const Trace& first, const Trace& second) {
	double largest = 0.0;

	for (std::size_t index = 0; index < first.size(); ++index) {
		const double difference = std::fabs(first[index] - second[index]);

		if (difference > largest) {
			largest = difference;
		}
	}

	return largest;
}


}


int main() {
	Trace frictionless{};
	Trace uncompensated{};
	Trace compensated{};

	Run<Ideal>(false, frictionless);
	Run<Rough>(false, uncompensated);
	const double residual = Run<Rough>(true, compensated);

	// The compensation cancels the friction at every tick to the rounding of float.
	VHAL_CHECK(residual <= residualBound);

	// Without the compensation the friction changes the speed; with it the loop stays much closer to the frictionless loop.
	const double uncompensatedDistance = LargestDifference(uncompensated, frictionless);
	const double compensatedDistance = LargestDifference(compensated, frictionless);

	VHAL_CHECK(uncompensatedDistance >= presenceBound);
	VHAL_CHECK(compensatedDistance <= matchRatio * uncompensatedDistance);

	return VhalCheck::Finish("TestFrictionLoop");
}
