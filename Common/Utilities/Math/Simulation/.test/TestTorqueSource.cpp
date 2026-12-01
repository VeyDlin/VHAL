#include <Utilities/Math/Simulation/Mechanics/Loads.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <VhalCheck.h>
#include <cmath>


// Checks of the torque-driven input: a torque command on a rotor with viscous friction follows the rotor's step response
// wm(t) = (Te - tau_load) / b (1 - exp(-b t / J)), with and without a constant load. The plant is advanced by control periods, so the
// check is of the whole plant (the chain, the substeps and the latch), not of the block alone.
namespace {


// J = 0.5 kg m^2, b = 0.4 N m s/rad: the time constant J / b is 1.25 s. The drive torque is 2 N m.
using Coast = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Rotor>()
			.Inertia(0.5)
			.Viscous(0.4)
		.Add<Simulation::TorqueSource>()
			.Command(2.0)
		.Substeps(20);
}>;

// The same with a constant load of 0.5 N m that opposes the rotation.
using Loaded = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Rotor>()
			.Inertia(0.5)
			.Viscous(0.4)
		.Add<Simulation::TorqueSource>()
			.Command(2.0)
		.Add<Simulation::ConstantLoad>()
			.Torque(0.5)
		.Substeps(20);
}>;


}


int main() {
	// Coast: w(2 s) = 5 (1 - exp(-1.6)). The period is 0.01 s and the plant runs 200 of them.
	{
		Coast plant;
		for (int i = 0; i < 200; i++) {
			plant.Advance(0.01);
		}

		VHAL_CHECK_NEAR(plant.Get<Simulation::Rotor>().Speed(), 5.0 * (1.0 - std::exp(-1.6)), 1.0e-9);
		VHAL_CHECK(plant.Get<Simulation::TorqueSource>().Command() == 2.0);
	}

	// Loaded: the net torque is 1.5 N m, so w(2 s) = 3.75 (1 - exp(-1.6)).
	{
		Loaded plant;
		for (int i = 0; i < 200; i++) {
			plant.Advance(0.01);
		}

		VHAL_CHECK_NEAR(plant.Get<Simulation::Rotor>().Speed(), 3.75 * (1.0 - std::exp(-1.6)), 1.0e-9);
	}

	return VhalCheck::Finish("TestTorqueSource");
}
