#include <Utilities/Math/Compensation/Gravity/Gravity.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <Utilities/Math/Simulation/Integrator.h>
#include <Utilities/Math/Simulation/Mechanics/GravityLink.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>


// The closed loop of the gravity compensation on the single-link plant. The plant has its own equation (GravityLink.h): the
// moment m g l cos(theta) about the joint, with theta in radians. The loop is a position controller with a derivative term and the
// gravity feedforward:
//
//   Te = G(theta) + Kp (ref - theta) - Kd w,     G = the compensation's Torque at the measured angle, in turns
//
// Parameters: J = 0.005 kg m^2, m = 0.5 kg, l = 0.1 m, b = 0.02 N m s, so m g l = 0.4903325 N m. Kp = 2 N m/rad, Kd = 0.1 N m s/rad.
// The closed loop is J theta'' + (b + Kd) theta' + Kp theta = Kp ref + [the gravity error]: the natural frequency is sqrt(Kp / J)
// = 20 rad/s and the damping ratio is (b + Kd) / (2 sqrt(Kp J)) = 0.6, so the transient decays as exp(-12 t), and 3 s is 36 time
// constants. The torque is held for one tick of 1 ms, and the plant is integrated by the RK4 of Simulation/Integrator.h.
//
// Bounds, derived before the run. With the feedforward, the equilibrium is theta = ref: the only error is the difference between the
// compensation's torque and the plant's moment, which is rounding in double (about 1e-16 N m) divided by Kp, so below 1e-14 rad, plus
// the decay of the start error 0.3 rad by exp(-36) (below 1e-16 rad). The check allows 1e-6 rad, which leaves a wide margin on both
// terms. Without the feedforward the equilibrium is the root of Kp (ref - theta) = m g l cos(theta); the check is the residual of that
// equation at the simulated angle, with a bound of 1e-6 N m. The residual is J theta'' + (b + Kd) omega at the simulated state. The
// RK4 local error of a mode at the rate 20 rad/s and the 1 ms step is (0.02)^5 / 120, about 3e-11 of the amplitude per step. The
// amplitude is 0.3 rad and decays as exp(-12 t), so the steps that matter are about 1 / (12 h) = 83, and the summed state error is
// about 0.3 * 3e-11 * 83 = 7e-10 rad. The residual is J (20)^2 times that, about 1.4e-9 N m. The check allows 1e-6 N m, a margin of
// about 700.
namespace {


using Link = Simulation::GravityLink<double>;


using Gravity = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<double>().Link(0.5, 0.1);
}>;


struct LinkBus : Link::Signals {
	double torque = 0.0;
};


constexpr double kp = 2.0;
constexpr double kd = 0.1;
constexpr double reference = 0.3;
constexpr double tick = 1.0e-3;
constexpr int ticks = 3000;
constexpr double moment = 0.5 * 9.80665 * 0.1;


// Runs the loop for ticks ticks from rest at angle 0. The feedforward is used when withFeedforward is set.
std::array<double, 2> Run(bool withFeedforward) {
	Link link;
	link.SetInertia(0.005);
	link.SetMass(0.5);
	link.SetLength(0.1);
	link.SetViscous(0.02);

	Gravity gravity;
	std::array<double, 2> state = {0.0, 0.0};

	for (int i = 0; i < ticks; i++) {
		const double feedforward = withFeedforward
			? gravity.Torque(state[1] / Simulation::TwoPi<double>())
			: 0.0;
		const double torque = feedforward + kp * (reference - state[1]) - kd * state[0];

		auto evaluator = [&link, torque](const double* stateValues, double* derivativeValues) {
			LinkBus bus;
			bus.torque = torque;
			link.Publish(stateValues, bus);
			link.Derivative(stateValues, bus, derivativeValues);
		};

		Simulation::Integrator<double, 2>::Step(state, tick, evaluator);
	}

	return state;
}


}


int main() {
	// With the feedforward the link settles at the reference, at rest.
	{
		const std::array<double, 2> end = Run(true);
		VHAL_CHECK(std::fabs(end[1] - reference) <= 1.0e-6);
		VHAL_CHECK(std::fabs(end[0]) <= 1.0e-6);
	}

	// Without the feedforward the equilibrium is the root of Kp (ref - theta) = m g l cos(theta): the gravity sag is about 0.245 rad
	// here, so the link does not reach the reference. The residual of the equation at the simulated angle checks the plant's moment.
	{
		const std::array<double, 2> end = Run(false);
		const double residual = kp * (reference - end[1]) - moment * std::cos(end[1]);

		VHAL_CHECK(std::fabs(end[0]) <= 1.0e-6);
		VHAL_CHECK(std::fabs(residual) <= 1.0e-6);
		VHAL_CHECK(std::fabs(end[1] - reference) > 0.1);
	}

	return VhalCheck::Finish("TestGravityLoop");
}
