#include "Harness.h"
#include <VhalCheck.h>
#include <Utilities/Math/Simulation/Mechanics/TwoMassShaft.h>
#include <cmath>
#include <concepts>
#include <cstddef>


// Checks of the two-mass shaft: with no torque and no friction, the twist between the two sides oscillates at
// w = sqrt(k (Jm + Jl) / (Jm Jl)) (Krause et al., the two-inertia model), and the centre of the two inertias does not move.
namespace {


using Shaft = Simulation::TwoMassShaft<double>;


struct ShaftBus : Shaft::Signals {
	double torque = 0.0;
};


// One input of the golden check: the torque, the two viscous coefficients and the four states (motor speed, motor angle, load
// speed, load angle). The inertias are 0.0033 and 0.0047, the stiffness 0.8 and the damping 0.05 in every case.
struct GoldenCase {
	double torque;
	double motorViscous;
	double loadViscous;
	double states[4];
};


constexpr GoldenCase goldenCases[] = {
	{0.7, 0.1, 0.2, {3.7, 0.4, -1.1, 0.25}},
	{-1.3, 0.37, 0.05, {-2.9, 1.2, 0.6, -0.8}},
	{2.5, 0.0123, 0.0457, {0.013, -0.3, 0.9, 0.2}},
	{0.05, 0.9, 0.7, {0.0, 0.5, 0.5, 0.5}},
	{1.0e-3, 2.0e-3, 1.0e-3, {1.0e2, 0.01, -0.01, 3.0}},
	{3.14159, 0.271828, 0.577215, {-41.9, 0.7, 2.2, -0.9}},
};


// The golden values of the motor and load derivatives, bit for bit, per case: the motor value, then the load value. They come from
// the expressions of TwoMassShaft::Derivative before its friction terms moved to Models/Friction.h, at commit 07e5dd2^, with the spring stiffness * twist + damping * twistRate and
// load zero, evaluated on the host with -ffp-contract=off and printed as hexadecimal floats.
constexpr double floatGolden[6][2] = {
	{-0x1.22e8cep+3, 0x1.ed9df8p+6},
	{-0x1.f49b24p+8, 0x1.28cefcp+8},
	{0x1.be16e2p+9, -0x1.9d2caap+6},
	{0x1.6ba2eap+4, -0x1.3f262p+6},
	{-0x1.a960fcp+9, 0x1.158048p+9},
	{0x1.24bb12p+12, -0x1.d2fe8cp+8},
};


constexpr double doubleGolden[6][2] = {
	{-0x1.22e8ba2e8ba5p+3, 0x1.ed9df51b3bea4p+6},
	{-0x1.f49b26c9b26cap+8, 0x1.28cefa8d9df52p+8},
	{0x1.be16e383a16b7p+9, -0x1.9d2ca9f0bfba5p+6},
	{0x1.6ba2e8ba2e8bbp+4, -0x1.3f2620ae4c416p+6},
	{-0x1.a960f83e0f84p+9, 0x1.158045b81a251p+9},
	{0x1.24bb11ef7debcp+12, -0x1.d2fe87843f9e7p+8},
};


template<std::floating_point T>
void CheckGolden(const double (&expected)[6][2]) {
	struct Bus {
		T torque = 0;
	};

	for (std::size_t i = 0; i < 6; i++) {
		const GoldenCase& c = goldenCases[i];
		Simulation::TwoMassShaft<T> shaft;
		shaft.SetMotorInertia(static_cast<T>(0.0033));
		shaft.SetLoadInertia(static_cast<T>(0.0047));
		shaft.SetStiffness(static_cast<T>(0.8));
		shaft.SetDamping(static_cast<T>(0.05));
		shaft.SetMotorViscous(static_cast<T>(c.motorViscous));
		shaft.SetLoadViscous(static_cast<T>(c.loadViscous));

		T state[4] = {};
		for (std::size_t k = 0; k < 4; k++) {
			state[k] = static_cast<T>(c.states[k]);
		}

		T derivative[4] = {};
		Bus bus;
		bus.torque = static_cast<T>(c.torque);
		shaft.Derivative(state, bus, derivative);

		VHAL_CHECK(derivative[0] == static_cast<T>(expected[i][0]));
		VHAL_CHECK(derivative[2] == static_cast<T>(expected[i][1]));
	}
}


}


int main() {
	CheckGolden<float>(floatGolden);
	CheckGolden<double>(doubleGolden);

	// Test values: Jm = 1e-3, Jl = 4e-3, k = 100, no damping and no friction.
	const double motorInertia = 1.0e-3;
	const double loadInertia = 4.0e-3;
	const double stiffness = 100.0;
	const double omega = std::sqrt(stiffness * (motorInertia + loadInertia) / (motorInertia * loadInertia));
	const double period = 2.0 * 3.141592653589793 / omega;
	const double initialTwist = 0.1;

	Shaft shaft;
	shaft.SetMotorInertia(motorInertia);
	shaft.SetLoadInertia(loadInertia);
	shaft.SetStiffness(stiffness);
	shaft.SetInitialMotorAngle(initialTwist);

	BlockRun<Shaft, ShaftBus> run(shaft);
	const int steps = 4000;
	const double step = period / static_cast<double>(steps);

	// The twist is 0.1 cos(omega t) from rest, so it is zero at a quarter period and -0.1 at half a period.
	for (int i = 0; i < steps / 4; i++) {
		run.Step(step);
	}

	const double quarterTwist = run.state[1] - run.state[3];
	VHAL_CHECK_NEAR(quarterTwist, 0.0, 1.0e-6);

	for (int i = 0; i < steps / 4; i++) {
		run.Step(step);
	}

	const double halfTwist = run.state[1] - run.state[3];
	VHAL_CHECK_NEAR(halfTwist, -initialTwist, 1.0e-6);

	// With no net torque the momentum is zero, so Jm thm + Jl thl stays at its initial value Jm * 0.1.
	const double centre = motorInertia * run.state[1] + loadInertia * run.state[3];
	VHAL_CHECK_NEAR(centre, motorInertia * initialTwist, 1.0e-9);

	return VhalCheck::Finish("Simulation two-mass shaft");
}
