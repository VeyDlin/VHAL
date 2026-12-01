#include "Harness.h"
#include <VhalCheck.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <Utilities/Math/Simulation/Mechanics/GravityLink.h>
#include <cmath>
#include <cstddef>


// Checks of the single-link gravity plant against its equations: J dw/dt = Te - m g l cos(theta) - b w and d(theta)/dt = w, with the
// angle theta in radians from the horizontal and g = 9.80665 m/s^2 (the standard gravity, 3rd CGPM (1901), declaration 2, item 3).
// The expected values are written from those equations: the plant is checked on its own physics, not through the compensation.
namespace {


using Link = Simulation::GravityLink<double>;


struct LinkBus : Link::Signals {
	double torque = 0.0;
};


// J = 0.005 kg m^2, m = 0.5 kg, l = 0.1 m, b = 0.02 N m s. The moment m g l is 0.4903325 N m.
Link MakeLink() {
	Link link;
	link.SetInertia(0.005);
	link.SetMass(0.5);
	link.SetLength(0.1);
	link.SetViscous(0.02);
	return link;
}


bool Near(double value, double expected, double tolerance) {
	return std::fabs(value - expected) <= tolerance;
}


}


int main() {
	const double moment = 0.5 * Simulation::StandardGravity<double>() * 0.1;

	// Horizontal and at rest with no torque: the weight falls about the joint with the full moment, so dw/dt = -m g l / J.
	{
		BlockRun<Link, LinkBus> run(MakeLink());
		run.state[0] = 0.0;
		run.state[1] = 0.0;
		double derivative[2] = {0.0, 0.0};
		run.Evaluate(run.state.data(), derivative);
		VHAL_CHECK(Near(derivative[0], -moment / 0.005, 1.0e-9));
		VHAL_CHECK(Near(derivative[1], 0.0, 1.0e-12));
	}

	// Vertical arm (theta = pi/2): no moment, so the gravity term vanishes.
	{
		BlockRun<Link, LinkBus> run(MakeLink());
		run.state[0] = 0.0;
		run.state[1] = 0.5 * Simulation::Pi<double>();
		double derivative[2] = {0.0, 0.0};
		run.Evaluate(run.state.data(), derivative);
		VHAL_CHECK(Near(derivative[0], 0.0, 1.0e-9));
	}

	// Arm pointing the other way (theta = pi): the moment reverses, so the link swings back, dw/dt = +m g l / J.
	{
		BlockRun<Link, LinkBus> run(MakeLink());
		run.state[0] = 0.0;
		run.state[1] = Simulation::Pi<double>();
		double derivative[2] = {0.0, 0.0};
		run.Evaluate(run.state.data(), derivative);
		VHAL_CHECK(Near(derivative[0], moment / 0.005, 1.0e-9));
	}

	// Equilibrium: a torque equal to m g l cos(theta) holds the link at theta = 0.3 rad with no acceleration.
	{
		BlockRun<Link, LinkBus> run(MakeLink());
		run.state[0] = 0.0;
		run.state[1] = 0.3;
		run.inputs.torque = moment * std::cos(0.3);
		double derivative[2] = {0.0, 0.0};
		run.Evaluate(run.state.data(), derivative);
		VHAL_CHECK(Near(derivative[0], 0.0, 1.0e-9));
	}

	// The viscous term opposes the speed: at theta = 0 with w = 2 rad/s and no torque, dw/dt = (-m g l - b w) / J.
	{
		BlockRun<Link, LinkBus> run(MakeLink());
		run.state[0] = 2.0;
		run.state[1] = 0.0;
		double derivative[2] = {0.0, 0.0};
		run.Evaluate(run.state.data(), derivative);
		VHAL_CHECK(Near(derivative[0], (-moment - 0.02 * 2.0) / 0.005, 1.0e-9));
		VHAL_CHECK(Near(derivative[1], 2.0, 1.0e-12));
	}

	// The published signals are the states as they are.
	{
		BlockRun<Link, LinkBus> run(MakeLink());
		run.state[0] = 0.7;
		run.state[1] = 1.2;
		const LinkBus published = run.Published();
		VHAL_CHECK(Near(published.speed, 0.7, 0.0));
		VHAL_CHECK(Near(published.thetaM, 1.2, 0.0));
	}

	return VhalCheck::Finish("TestGravityLink");
}
