#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Simulation/Integrator.h>
#include <Utilities/Math/Simulation/Mechanics/GravityLink.h>
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>


// Closed-loop host tests of the radial-basis network as the feedforward of a PID controller, on the single link under gravity
// (Simulation::GravityLink: J = 0.005 kg m^2, m = 0.5 kg, l = 0.1 m, b = 0.02 N m s). The torque is the command of the shared
// Simulation::TorqueSource block, published on the bus of the link. The gravity moment m g l cos(theta) is the angle-dependent load, and
// the network learns it.
//
// The controller is a PD on the angle (Kp = 2 N m/rad, Kd = 0.12 N m s/rad) with the network as its feedforward. Its output is the torque,
// limited to +-1 N m. The feedback term, the output less the feedforward, is the error of the feedback-error law: each tick the network
// learns from it with gamma = 5 at 1 kHz. Without the feedforward the PD holds the link at an angle error of m g l cos(theta) / Kp, which is
// up to 0.25 rad, so the feedforward is what the test measures.
//
// The reference is 0.6 sin(2 pi t / 4 s) for 8 s. The run repeats four times from rest, with the weights kept between the runs.
//
// No bound is claimed for the closed loop. The ultimate bound of the learning law is not available in this build: its leak term (the sigma
// modification) is deferred, and the bound needs that leak (d-rbf.md section 4c). The test reports the measured RMS tracking error of each
// run and of a run with no feedforward (printed on the host), and checks the directions: the error falls from run to run, the last run is
// below the run with no feedforward, the output at a fixed input does not change while the network is frozen at the limit, and it does
// change while the network is not frozen. It checks at every tick that each weight stays within the weight bound, which is the modelling
// rule of the network (the clamp after each step). The per-tick invariant of the learning error and the sign reversal of the scratch
// checks are not run here.
//
// The learning step is inside its own stability condition: Ts gamma N = 1e-3 * 5 * 9 = 0.045, below 2. The learned feedforward acts on the
// torque residual with the integral-like rate gamma phi <= 5 1/s, below the PD's natural frequency sqrt(Kp / J) = 20 rad/s.


namespace {


constexpr double kPi = 3.141592653589793;
constexpr double kInertia = 0.005;
constexpr double kMass = 0.5;
constexpr double kLength = 0.1;
constexpr double kViscous = 0.02;
constexpr double kProportional = 2.0;
constexpr double kDerivative = 0.12;
constexpr double kTorqueLimit = 1.0;
constexpr double kLearningGain = 5.0;
constexpr double kWeightBound = 1.0;
constexpr double kAmplitude = 0.6;
constexpr double kReferencePeriod = 4.0;
constexpr double kStep = 2.0;
constexpr double kPeriod = 1.0e-3;
constexpr std::uint32_t kRate = 1000;
constexpr std::size_t kTicks = 8000;
constexpr std::size_t kFreezeTicks = 300;
constexpr std::size_t kRuns = 4;


using Link = Simulation::GravityLink<double>;


// The learned feedforward: nine Gaussian centres on [-1, 1] rad (spacing and width 0.25 rad), learning at gamma = 5, the weights clamped
// to [-1, 1] N m, and the freeze that the caller sets at the torque limit.
using Network = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(9, -1.0, 1.0)
		.Learning(kLearningGain)
		.FixedRate(kRate)
		.WeightBound(kWeightBound)
		.Freezable()
		.Weights(0.0);
}>;


// The PD with the feedforward, the torque limit at the bus range of +-1 N m.
using PidController = PID::Controller<+[] {
	return PID::Builder<double>()
		.Proportional(kProportional)
		.Derivative(kDerivative)
		.Feedforward()
		.OutputLimits(-kTorqueLimit, kTorqueLimit)
		.FixedRate(kRate);
}>;


using Torque = Simulation::TorqueSource<double>;


// The bus of the link under the torque: the signals of the link and the shared torque block.
struct Bus : Link::Signals, Torque::Signals {
};


// The right-hand side of the link: the torque block publishes its command, then the link publishes its states and takes its derivative.
struct Evaluator {
	const Torque* source;
	const Link* link;


	void operator()(const double* stateValues, double* derivativeValues) const {
		Bus bus;
		source->Publish(stateValues, bus);
		link->Publish(stateValues, bus);
		link->Derivative(stateValues, bus, derivativeValues);
	}
};


Link MakeLink() {
	Link link;
	link.SetInertia(kInertia);
	link.SetMass(kMass);
	link.SetLength(kLength);
	link.SetViscous(kViscous);
	return link;
}


// One period of the link under the torque: the command is set on the torque block, then the Runge-Kutta step of the integrator.
void StepLink(const Link& link, Torque& source, std::array<double, 2>& state, double torque) {
	source.SetCommand(torque);
	Evaluator evaluator{ &source, &link };
	Simulation::Integrator<double, 2>::Step(state, kPeriod, evaluator);
}


// True when every weight is within the weight bound: the clamp after each learning step keeps it there.
bool WeightsWithinBound(const Network& network) {
	for (std::uint32_t index = 0; index < 9; ++index) {
		if (std::fabs(network.Weight(index)) > kWeightBound) {
			return false;
		}
	}
	return true;
}


// The root mean square of reference minus angle over one run of the reference from rest. With useFeedforward the feedforward is the
// network's output at the angle; with learn the network learns from the feedback term each tick, frozen while the torque is at its limit.
double RunTracking(Network& network, bool useFeedforward, bool learn) {
	const Link link = MakeLink();
	std::array<double, 2> state{};
	link.Initialize(state.data());
	PidController pid;
	Torque source;
	double squared = 0.0;

	for (std::size_t tick = 0; tick < kTicks; ++tick) {
		const double time = static_cast<double>(tick) * kPeriod;
		const double reference = kAmplitude * std::sin(2.0 * kPi * time / kReferencePeriod);
		const double angle = state[1];
		double feedforward = 0.0;

		if (useFeedforward) {
			network.Update(angle);
			feedforward = network.Output();
		}
		pid.SetFeedforward(feedforward);
		pid.SetReference(reference);
		pid.SetFeedback(angle);
		pid.Resolve();

		const double torque = pid.Get();
		if (useFeedforward && learn) {
			network.SetFrozen(std::fabs(torque) >= kTorqueLimit);
			network.Learn(torque - feedforward);
			VHAL_CHECK(WeightsWithinBound(network));
		}
		StepLink(link, source, state, torque);
		squared += (reference - angle) * (reference - angle);
	}
	return std::sqrt(squared / static_cast<double>(kTicks));
}


// The freeze at the limit: a step to 2 rad saturates the torque at once. While the torque is at its limit the caller freezes the network,
// so the output at a fixed input does not change through the learning call. Outside the limit the output must change, which shows that
// the check is not trivially true.
void CheckFreezeAtLimit() {
	constexpr double probe = 0.25;
	Network network;
	const Link link = MakeLink();
	std::array<double, 2> state{};
	link.Initialize(state.data());
	PidController pid;
	Torque source;
	std::size_t saturated = 0;
	std::size_t moved = 0;

	for (std::size_t tick = 0; tick < kFreezeTicks; ++tick) {
		const double angle = state[1];
		network.Update(angle);
		const double feedforward = network.Output();
		pid.SetFeedforward(feedforward);
		pid.SetReference(kStep);
		pid.SetFeedback(angle);
		pid.Resolve();

		const double torque = pid.Get();
		const bool atLimit = std::fabs(torque) >= kTorqueLimit;

		network.Update(probe);
		const double before = network.Output();
		network.Update(angle);
		network.SetFrozen(atLimit);
		network.Learn(torque - feedforward);
		network.Update(probe);
		const double after = network.Output();

		if (atLimit) {
			++saturated;
			VHAL_CHECK(after == before);
		} else if (after != before) {
			++moved;
		}
		VHAL_CHECK(WeightsWithinBound(network));
		StepLink(link, source, state, torque);
	}
	VHAL_CHECK(saturated > 0);
	VHAL_CHECK(moved > 0);
}


}


int main() {
	Network network;
	std::array<double, kRuns> rms{};

	for (std::size_t run = 0; run < kRuns; ++run) {
		rms[run] = RunTracking(network, true, true);
		std::printf("closed loop run %zu: RMS tracking error %.5f rad\n", run + 1, rms[run]);
	}

	Network unused;
	const double baseline = RunTracking(unused, false, false);
	std::printf("closed loop without feedforward: RMS tracking error %.5f rad\n", baseline);

	for (std::size_t run = 0; run + 1 < kRuns; ++run) {
		VHAL_CHECK(rms[run + 1] < rms[run]);
	}
	VHAL_CHECK(rms[kRuns - 1] < baseline);

	CheckFreezeAtLimit();

	return VhalCheck::Finish("RadialBasisClosedLoop");
}
