#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>


// Checks of the friction compensation against the plant, d-compensation.md section 7. The shared equation: the compensation with band
// zero gives the rotor's friction torque at 1000 speeds. The band: the difference between the compensation and the rotor inside the band
// is bounded, at its edges and at its centre. The unit is turns per second, the viscous coefficient N m per turn/s and the Coulomb torque
// N m, as the compensation takes them; the rotor is the plant's, and its friction is taken from its own speed derivative.
namespace {


using Plant = Simulation::Rotor<double>;


struct ShaftBus : Plant::Signals {
	double torque = 0.0;
};


constexpr std::size_t speedCount = 1000;
constexpr double plantViscous = 0.3;
constexpr double plantCoulomb = 0.2;
constexpr double band = 0.5;

// The band check's bound. Each compensation value is 0.2 times a smoothed sign that has one rounding of its quotient, and the
// product has one more. A value of 0.2 has a unit in the last place of 2^-55 (about 2.8e-17), so the rounding of the two operations
// is at most about 0.2 * 2 * 2^-53 = 4.4e-17. The check allows 1.0e-16, which the derivation above sets before the run.
constexpr double bandTolerance = 1.0e-16;


// The rotor's friction torque, N m, at a speed. The rotor's derivative of its speed with the torque input zero, the load zero and the
// inertia one is -(b w + tc sign(w)), so the friction is the negative of the derivative: the plant's own expression, not a copy of it.
double PlantFriction(double viscous, double coulomb, double speed) {
	Plant rotor;
	rotor.SetInertia(1.0);
	rotor.SetViscous(viscous);
	rotor.SetCoulomb(coulomb);

	ShaftBus bus;
	bus.torque = 0.0;

	const double state[Plant::states] = {speed, 0.0};
	double derivative[Plant::states] = {0.0, 0.0};

	rotor.Derivative(state, bus, derivative);

	return -derivative[0];
}


// The speed of the k-th of the speedCount samples over [-limit, limit], both ends included.
double SampleSpeed(std::size_t k, double limit) {
	return -limit + 2.0 * limit * static_cast<double>(k) / static_cast<double>(speedCount - 1);
}


// The number of samples at which the compensation differs from the plant's friction, over the speeds [-3, 3] turn/s.
template<typename Comp>
std::size_t CountMismatches(const Comp& comp, double viscous, double coulomb) {
	std::size_t count = 0;

	for (std::size_t k = 0; k < speedCount; ++k) {
		const double speed = SampleSpeed(k, 3.0);

		if (comp.Compensate(speed) != PlantFriction(viscous, coulomb, speed)) {
			++count;
		}
	}

	return count;
}


// The compensation with band zero: the viscous term and the Coulomb term with the plain sign, the same as the rotor's equation.
using Shared = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<double>().Coulomb(plantCoulomb).Viscous(plantViscous);
}>;

// A mutant of the same configuration with the Coulomb torque changed by 5 percent: the check must refuse it (the teeth of the check).
using Mutant = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<double>().Coulomb(plantCoulomb * 1.05).Viscous(plantViscous);
}>;

// The compensation with a band of 0.5 turn/s and no viscous term, against the rotor with the same Coulomb torque and no viscous term.
using Banded = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<double>().Coulomb(plantCoulomb).Band(band);
}>;


}


int main() {
	// The shared equation. The two expressions evaluate the same operations in the same order (the viscous product, then the Coulomb
	// product with the plain sign), the inertia is one, and a negation is exact, so the bound is zero and the check is equality. The
	// speeds are 1000 samples over [-3, 3] turn/s, which include zero and both signs.
	const Shared shared;
	VHAL_CHECK(CountMismatches(shared, plantViscous, plantCoulomb) == 0);

	// The teeth: a 5 percent change of the Coulomb torque is a mismatch at almost every sample, so the check above would fail on it.
	const Mutant mutant;
	VHAL_CHECK(CountMismatches(mutant, plantViscous, plantCoulomb) > speedCount / 2);

	// The band. Inside the band |w| < band the compensation's sign is s = w / band and the plant's is sign(w), so the difference is
	// tc (s - sign(w)), and its magnitude is tc (1 - |s|). The bound is derived from that expression with the band's own sign: at the two
	// edges s = +-1 the difference is zero, and at the centre s = 0 and sign(0) = 0 it is zero too. The rest of the band is sampled at
	// 1000 speeds, and each difference is checked against tc (1 - |s|) plus the rounding bound above.
	const Banded banded;
	const double edgeLow = -band;
	const double edgeHigh = band;

	VHAL_CHECK(std::fabs(banded.Compensate(edgeLow) - PlantFriction(0.0, plantCoulomb, edgeLow)) <= bandTolerance);
	VHAL_CHECK(std::fabs(banded.Compensate(edgeHigh) - PlantFriction(0.0, plantCoulomb, edgeHigh)) <= bandTolerance);
	VHAL_CHECK(banded.Compensate(0.0) == PlantFriction(0.0, plantCoulomb, 0.0));

	for (std::size_t k = 0; k < speedCount; ++k) {
		const double speed = SampleSpeed(k, band);
		const double smooth = speed / band;
		const double difference = banded.Compensate(speed) - PlantFriction(0.0, plantCoulomb, speed);
		const double bound = plantCoulomb * (1.0 - std::fabs(smooth));

		VHAL_CHECK(std::fabs(difference) <= bound + bandTolerance);
	}

	return VhalCheck::Finish("TestFrictionRotor");
}
