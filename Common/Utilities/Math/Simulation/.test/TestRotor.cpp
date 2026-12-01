#include "Harness.h"
#include <VhalCheck.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <cmath>
#include <concepts>
#include <cstddef>


// Checks of the rotor against its equations: the mechanical time constant of a coast and the linear deceleration of a Coulomb
// friction. The rotor takes its torque from a bus that has no other signal, which also checks that the optional loads are read
// only when present.
namespace {


using Shaft = Simulation::Rotor<double>;


struct ShaftBus : Shaft::Signals {
	double torque = 0.0;
};


// One input of the golden check: the torque, the viscous and Coulomb coefficients, and the speed. The inertia is 0.0033 in every case.
struct GoldenCase {
	double torque;
	double viscous;
	double coulomb;
	double speed;
};


constexpr GoldenCase goldenCases[] = {
	{0.7, 0.1, 0.3, 3.7},
	{-1.3, 0.37, 0.11, -2.9},
	{2.5, 0.0123, 0.0457, 0.013},
	{0.05, 0.9, 0.7, 0.0},
	{1.0e-3, 2.0e-3, 1.0e-3, 1.0e2},
	{3.14159, 0.271828, 0.577215, -41.9},
};


// The golden values of the speed derivative, bit for bit. They come from the expression of Rotor::Derivative before its friction
// terms moved to Models/Friction.h, at commit 07e5dd2^, (torque - load - viscous * speed - coulomb * Sign(speed)) / inertia with load zero, evaluated on the host with
// -ffp-contract=off and printed as hexadecimal floats. A float value is exact in the double that holds it.
constexpr double floatGolden[] = {
	0x1.22e8a8p+3,
	-0x1.1ba2d6p+5,
	0x1.73d6e2p+9,
	0x1.e4d936p+3,
	-0x1.e4d936p+5,
	0x1.1e24d8p+12,
};


constexpr double doubleGolden[] = {
	0x1.22e8ba2e8ba2p+3,
	-0x1.1ba2e8ba2e8bep+5,
	0x1.73d6e383a16b7p+9,
	0x1.e4d9364d9364ep+3,
	-0x1.e4d9364d9364ep+5,
	0x1.1e24d6fa5a3c8p+12,
};


template<std::floating_point T>
void CheckGolden(const double (&expected)[6]) {
	struct Bus {
		T torque = 0;
	};

	for (std::size_t i = 0; i < 6; i++) {
		const GoldenCase& c = goldenCases[i];
		Simulation::Rotor<T> rotor;
		rotor.SetInertia(static_cast<T>(0.0033));
		rotor.SetViscous(static_cast<T>(c.viscous));
		rotor.SetCoulomb(static_cast<T>(c.coulomb));

		const T state[2] = {static_cast<T>(c.speed), static_cast<T>(0)};
		T derivative[2] = {static_cast<T>(0), static_cast<T>(0)};
		Bus bus;
		bus.torque = static_cast<T>(c.torque);
		rotor.Derivative(state, bus, derivative);

		VHAL_CHECK(derivative[0] == static_cast<T>(expected[i]));
	}
}


}


int main() {
	CheckGolden<float>(floatGolden);
	CheckGolden<double>(doubleGolden);

	// Coast with viscous friction only: wm(t) = wm0 exp(-t b / J). Test values: J = 1e-3, b = 2e-3, so b / J = 2 per second.
	{
		Shaft rotor;
		rotor.SetInertia(1.0e-3);
		rotor.SetViscous(2.0e-3);

		BlockRun<Shaft, ShaftBus> run(rotor);
		run.state[0] = 10.0;
		const int steps = 5000;

		for (int i = 0; i < steps; i++) {
			run.Step(0.5 / static_cast<double>(steps));
		}

		VHAL_CHECK_NEAR(run.state[0], 10.0 * std::exp(-1.0), 1.0e-7);
		VHAL_CHECK_NEAR(run.state[1], (10.0 / 2.0) * (1.0 - std::exp(-1.0)), 1.0e-6);
	}

	// Constant Coulomb friction with no torque: wm(t) = wm0 - tc t / J, a linear fall to zero. Test values: J = 1e-3, tc = 1e-3,
	// wm0 = 1, so the speed is 1 - t and reaches zero at t = 1. The check stops at 0.9 s, short of the sign change.
	{
		Shaft rotor;
		rotor.SetInertia(1.0e-3);
		rotor.SetCoulomb(1.0e-3);

		BlockRun<Shaft, ShaftBus> run(rotor);
		run.state[0] = 1.0;
		const int steps = 9000;

		for (int i = 0; i < steps; i++) {
			run.Step(0.9 / static_cast<double>(steps));
		}

		VHAL_CHECK_NEAR(run.state[0], 0.1, 1.0e-6);
	}

	// The torque drives the rotor: a constant torque from rest with no friction gives wm = (Te / J) t.
	{
		Shaft rotor;
		rotor.SetInertia(2.0e-3);

		BlockRun<Shaft, ShaftBus> run(rotor);
		run.inputs.torque = 0.004;
		const int steps = 1000;

		for (int i = 0; i < steps; i++) {
			run.Step(0.5 / static_cast<double>(steps));
		}

		VHAL_CHECK_NEAR(run.state[0], (0.004 / 2.0e-3) * 0.5, 1.0e-9);
		VHAL_CHECK_NEAR(run.state[1], 0.5 * (0.004 / 2.0e-3) * 0.5 * 0.5, 1.0e-9);
	}

	return VhalCheck::Finish("Simulation rotor");
}
