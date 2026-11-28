#include <Utilities/Math/PID/Cascade.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Simulation/Integrator.h>
#include <Utilities/Math/Simulation/Mechanics/Loads.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Mechanics/TwoMassShaft.h>
#include <Utilities/Math/Simulation/Motors/BrushedDc.h>
#include <Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdio>
#include <vector>


// Closed-loop host tests of the PID controller on the simulated plant. The plant is the maxon EC 45 flat set (25 C, 24 V), in its
// brushed-equivalent form: the armature is the terminal circuit (R = 1.03 ohm, L = 0.572 mH) with the torque constant Kt = 33.5 mN m/A,
// and the rotor inertia is J = 1.35e-5 kg m^2. The stall current V / R = 24 / 1.03 = 23.3 A matches the catalogue, and the mechanical
// time constant R J / Kt^2 = 12.4 ms matches line 15, so the terminal values are the right set for this model.
//
// The armature and the speed (state) equations are
//   L di/dt = V - R i - Kt w,    J dw/dt = Kt i - tau_load,
// with the transfer functions from the voltage to the speed, w = Kt V / D(s) and D(s) = a2 s^2 + a1 s + a0 with
// a2 = L J, a1 = R J, a0 = Kt^2. The poles of D are the electrical pole pe and the mechanical pole pm, pe pm = a0 / a2 and
// pe + pm = a1 / a2.
//
// The speed loop is the PI with Kp and Ki on the speed error, Ts = 50 us (20 kHz, zero-order hold on the voltage). Its closed loop
// characteristic is a2 s^3 + a1 s^2 + (a0 + Kt Kp) s + Kt Ki. With Ki = Kp pm the zero of the PI cancels the mechanical pole, and the
// characteristic is (s + pm)(a2 s^2 + a2 pe s + Kt Kp). The reference response is then the second-order system with
// wn^2 = Kt Kp / a2 and 2 zeta wn = pe, so zeta = 0.7 sets Kp = a2 wn^2 / Kt and wn = pe / 1.4 (1226 rad/s).
//
// The analytic responses are the partial fractions of the rational transfer functions, computed with the roots of the denominators
// (Durand-Kerner). They are exact for the continuous model; the sampled loop differs from them by the sampling.
//
// Sampling bound (stated before the runs, used by every pointwise check below): a zero-order hold on the voltage acts as a delay of
// Ts / 2 on the loop. For a step of the reference the pointwise difference is at most (Ts / 2) times the largest slope of the analytic
// response. The delay changes the damping of the second-order loop by wn Ts / 4 (here 0.0153), which moves the overshoot by about 0.6
// points (overshoot bound 0.01), and the 2 percent settling time by about 0.1 ms (settling bound 0.2 ms, which adds one sample).
// The control and plant steps are the same in the check: the plant is integrated with 4 RK4 substeps per period, so the integration
// error is far below every bound (the fastest pole, 1716 rad/s, times the substep 12.5 us is 0.02).


namespace {


using Complex = std::complex<double>;


constexpr double kPi = 3.141592653589793;
constexpr double kRate = 20000.0;
constexpr double kPeriod = 1.0 / kRate;

constexpr double kResistance = Simulation::MaxonEc45Flat251601::TerminalResistance;
constexpr double kInductance = Simulation::MaxonEc45Flat251601::TerminalInductance;
constexpr double kTorqueConstant = Simulation::MaxonEc45Flat251601::TorqueConstant;
constexpr double kRotorInertia = Simulation::MaxonEc45Flat251601::RotorInertia;
constexpr double kHeavyInertia = 20.0 * kRotorInertia;
constexpr double kShaftStiffness = 1000.0;
constexpr double kShaftDamping = 0.02;
constexpr double kBusVoltage = 24.0;
constexpr double kSettleBand = 0.02;


constexpr Simulation::BrushedDc<double>::Parameters kMotor{ kResistance, kInductance, kTorqueConstant };


// The rotor of the set, and the speed PI with its output limits at the bus.
using Drive = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::BrushedDc>(kMotor)
		.Add<Simulation::Rotor>()
		.Inertia(kRotorInertia)
		.Add<Simulation::ConstantLoad>()
		.Substeps(4);
}>;

using HeavyDrive = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::BrushedDc>(kMotor)
		.Add<Simulation::Rotor>()
		.Inertia(kHeavyInertia)
		.Add<Simulation::ConstantLoad>()
		.Substeps(4);
}>;

// A two-mass shaft: the motor and the load have the rotor inertia each, joined by a stiff spring. The speed loop reads the motor side,
// the position loop the load side.
using Shaft = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::BrushedDc>(kMotor)
		.Add<Simulation::TwoMassShaft>()
		.MotorInertia(kRotorInertia)
		.LoadInertia(kRotorInertia)
		.Stiffness(kShaftStiffness)
		.Damping(kShaftDamping)
		.Substeps(4);
}>;

// The speed PI. Its gains are set at run time from the design (SetProportional, SetIntegral); the builder gives placeholders.
using SpeedPi = PID::Controller<+[] {
	return PID::Builder<double>().Proportional(1.0).Integral(1.0).OutputLimits(-kBusVoltage, kBusVoltage).FixedRate(20000);
}>;

// The same PI with back-calculation, gain Kb = 1000 1/s (Kb Ts = 0.05, well inside 0 < Kb Ts < 2).
using SpeedPiBackCalculation = PID::Controller<+[] {
	return PID::Builder<double>()
		.Proportional(1.0)
		.Integral(1.0)
		.BackCalculation(1000.0)
		.OutputLimits(-kBusVoltage, kBusVoltage)
		.FixedRate(20000);
}>;

// The outer position loop: a P gain of 10 1/s on the load angle, cyclic over one turn (half a turn on either side), with its speed
// reference limited to 200 rad/s. It runs at 2 kHz, one tenth of the speed loop.
using Position = PID::Controller<+[] {
	return PID::Builder<double>()
		.Proportional(10.0)
		.CyclicInput(-kPi, kPi)
		.OutputLimits(-200.0, 200.0)
		.FixedRate(2000);
}>;

using PositionCascade = PID::Cascade<Position, SpeedPi, 10>;


// The gains of the speed PI for a motor of the given inertia: Kp = a2 wn^2 / Kt, Ki = Kp pm, with wn = pe / (2 zeta).
struct SpeedDesign {
	double proportional = 0.0;
	double integral = 0.0;
	double mechanicalPole = 0.0;
	double electricalPole = 0.0;
	double naturalFrequency = 0.0;
	double damping = 0.0;
};


SpeedDesign DesignSpeedLoop(double inertia, double damping) {
	SpeedDesign design;
	const double a2 = kInductance * inertia;
	const double a1 = kResistance * inertia;
	const double a0 = kTorqueConstant * kTorqueConstant;
	const double root = std::sqrt(a1 * a1 - 4.0 * a2 * a0);

	design.mechanicalPole = (a1 - root) / (2.0 * a2);
	design.electricalPole = (a1 + root) / (2.0 * a2);
	design.damping = damping;
	design.naturalFrequency = design.electricalPole / (2.0 * damping);
	design.proportional = a2 * design.naturalFrequency * design.naturalFrequency / kTorqueConstant;
	design.integral = design.proportional * design.mechanicalPole;
	return design;
}


// The monic characteristic polynomial of the speed loop for a plant inertia and the gains, lower coefficients c0, c1, c2 (c3 = 1):
// C(s) = s^3 + c2 s^2 + c1 s + c0, with the closed loop characteristic a2 C(s).
std::array<double, 3> Characteristic(double inertia, double proportional, double integral) {
	const double a2 = kInductance * inertia;
	const double a1 = kResistance * inertia;
	const double a0 = kTorqueConstant * kTorqueConstant;
	return { kTorqueConstant * integral / a2, (a0 + kTorqueConstant * proportional) / a2, a1 / a2 };
}


// Evaluates the monic polynomial z^N + sum lower[i] z^i.
template<std::size_t Order>
Complex EvaluatePolynomial(const std::array<double, Order>& lower, Complex point) {
	Complex value(1.0, 0.0);
	for (std::size_t index = Order; index-- > 0;) {
		value = value * point + lower[index];
	}
	return value;
}


// The roots of the monic polynomial by Durand-Kerner iteration, started on a circle of the Cauchy radius.
template<std::size_t Order>
std::array<Complex, Order> FindRoots(const std::array<double, Order>& lower) {
	double bound = 1.0;
	for (std::size_t index = 0; index < Order; ++index) {
		bound += std::fabs(lower[index]);
	}

	std::array<Complex, Order> roots{};
	const Complex seed(0.4, 0.9);
	Complex start(1.0, 0.0);
	for (std::size_t index = 0; index < Order; ++index) {
		roots[index] = start * bound;
		start *= seed;
	}

	for (int iteration = 0; iteration < 5000; ++iteration) {
		double largestStep = 0.0;
		for (std::size_t index = 0; index < Order; ++index) {
			Complex divisor(1.0, 0.0);
			for (std::size_t other = 0; other < Order; ++other) {
				if (other != index) {
					divisor *= roots[index] - roots[other];
				}
			}
			Complex step = EvaluatePolynomial<Order>(lower, roots[index]) / divisor;
			roots[index] -= step;
			largestStep = std::max(largestStep, std::abs(step));
		}
		if (largestStep <= 1e-12 * bound) {
			break;
		}
	}
	return roots;
}


// The time response of N(s) / D(s) to an impulse, from the partial fractions over the distinct roots p_k of D:
// y(t) = Re sum_k N(p_k) / D'(p_k) exp(p_k t). D is monic of degree Order with the lower coefficients given; N has degree below Order.
template<std::size_t Order>
class Response {
public:
	Response(const std::array<double, Order>& denominator, const std::array<double, Order>& numerator) : roots(FindRoots<Order>(denominator)) {
		for (std::size_t index = 0; index < Order; ++index) {
			Complex divisor(1.0, 0.0);
			for (std::size_t other = 0; other < Order; ++other) {
				if (other != index) {
					divisor *= roots[index] - roots[other];
				}
			}

			Complex value(0.0, 0.0);
			for (std::size_t term = Order; term-- > 0;) {
				value = value * roots[index] + numerator[term];
			}
			weights[index] = value / divisor;
		}
	}


	double At(double time) const {
		Complex sum(0.0, 0.0);
		for (std::size_t index = 0; index < Order; ++index) {
			sum += weights[index] * std::exp(roots[index] * time);
		}
		return sum.real();
	}


private:
	std::array<Complex, Order> roots;
	std::array<Complex, Order> weights{};
};


// The response of the speed to a reference step of size step, with the PI gains (the closed loop from the reference is
// Kt (Kp s + Ki) / a2 C(s), times step / s).
Response<4> StepResponse(double inertia, double proportional, double integral, double step) {
	const std::array<double, 3> c = Characteristic(inertia, proportional, integral);
	const double a2 = kInductance * inertia;
	return Response<4>(
		{ 0.0, c[0], c[1], c[2] },
		{ step * kTorqueConstant * integral / a2, step * kTorqueConstant * proportional / a2, 0.0, 0.0 });
}


// The response of the speed to a load torque step of size torque (a load that opposes the rotation, from rest, with no reference):
// the speed is -(L s + R) torque / (a2 C(s)).
Response<3> DisturbanceResponse(double inertia, double proportional, double integral, double torque) {
	const std::array<double, 3> c = Characteristic(inertia, proportional, integral);
	const double a2 = kInductance * inertia;
	return Response<3>(
		{ c[0], c[1], c[2] },
		{ -torque * kResistance / a2, -torque * kInductance / a2, 0.0 });
}


// The samples of an analytic response at the control grid: sample k is the time k Ts.
template<std::size_t Order>
std::vector<double> Sample(const Response<Order>& response, std::size_t count) {
	std::vector<double> samples;
	samples.reserve(count);
	for (std::size_t index = 0; index < count; ++index) {
		samples.push_back(response.At(static_cast<double>(index) * kPeriod));
	}
	return samples;
}


// The largest slope of an analytic response over the grid, by a central difference of 1e-3 Ts.
template<std::size_t Order>
double LargestSlope(const Response<Order>& response, std::size_t count) {
	const double half = kPeriod / 2000.0;
	double largest = 0.0;
	for (std::size_t index = 0; index < count; ++index) {
		const double time = static_cast<double>(index) * kPeriod;
		const double slope = (response.At(time + half) - response.At(time - half)) / (2.0 * half);
		largest = std::max(largest, std::fabs(slope));
	}
	return largest;
}


// The largest difference between a simulated trace and the samples of the analytic response.
double LargestDifference(const std::vector<double>& simulated, const std::vector<double>& analytic) {
	double largest = 0.0;
	for (std::size_t index = 0; index < simulated.size(); ++index) {
		largest = std::max(largest, std::fabs(simulated[index] - analytic[index]));
	}
	return largest;
}


struct StepShape {
	double overshoot = 0.0;
	double settling = 0.0;
	bool settled = false;
};


// The overshoot as a fraction of the step, and the time of the last sample outside the 2 percent band, plus one sample.
StepShape ShapeOf(const std::vector<double>& samples, double step) {
	StepShape shape;
	double peak = 0.0;
	std::size_t lastOutside = 0;
	for (std::size_t index = 0; index < samples.size(); ++index) {
		peak = std::max(peak, samples[index]);
		if (std::fabs(samples[index] - step) > kSettleBand * step) {
			lastOutside = index;
		}
	}
	shape.overshoot = (peak - step) / step;
	shape.settling = static_cast<double>(lastOutside + 1) * kPeriod;
	shape.settled = lastOutside + 1 < samples.size();
	return shape;
}


struct Trace {
	std::vector<double> speed;
	double peakCommand = 0.0;
};


// Runs the speed loop: the reference and the load torque are held over the run. The speed of sample k is the state at k Ts, before the
// control of that period; the command of the period is held for it.
template<typename Rig, typename Speed>
Trace RunSpeed(Rig& rig, Speed& controller, double reference, double load, std::size_t count) {
	Trace trace;
	trace.speed.reserve(count);
	rig.template Get<Simulation::ConstantLoad>().SetTorque(load);

	for (std::size_t index = 0; index < count; ++index) {
		const double measured = rig.template Get<Simulation::Rotor>().Speed();
		trace.speed.push_back(measured);

		controller.SetReference(reference).SetFeedback(measured).Resolve();
		const double command = controller.Get();
		trace.peakCommand = std::max(trace.peakCommand, std::fabs(command));
		rig.template Get<Simulation::BrushedDc>().SetVoltageCommand(command);
		rig.Advance(kPeriod);
	}
	return trace;
}


// Maps an angle to the half-open interval of one turn around zero.
double WrapToTurn(double angle) {
	return angle - 2.0 * kPi * std::round(angle / (2.0 * kPi));
}


// (a) A speed step of 40 rad/s (the command stays at 13.9 V, below the 24 V bus). The bounds, derived before the run:
//   - the analytic overshoot and settling time are those of the second-order loop (zeta 0.7, wn 1226 rad/s): overshoot 4.60 percent,
//     settling about 4.7 ms; the simulation's overshoot must agree within 0.01 and its settling time within 0.2 ms (the sampling);
//   - the trace agrees with the analytic response at every sample within (Ts / 2) times the largest slope of the response;
//   - the command stays below the bus, so the linear model holds.
void CheckSpeedStep(const SpeedDesign& design) {
	const double step = 40.0;
	const std::size_t count = 400;

	SpeedPi controller;
	controller.SetProportional(design.proportional).SetIntegral(design.integral);
	Drive drive;
	const Trace trace = RunSpeed(drive, controller, step, 0.0, count);

	const Response<4> analytic = StepResponse(kRotorInertia, design.proportional, design.integral, step);
	const std::vector<double> analyticSamples = Sample(analytic, count);
	const double pointwiseBound = 0.5 * kPeriod * LargestSlope(analytic, count);
	const double difference = LargestDifference(trace.speed, analyticSamples);

	const StepShape simulated = ShapeOf(trace.speed, step);
	const StepShape reference = ShapeOf(analyticSamples, step);
	const double overshootDifference = std::fabs(simulated.overshoot - reference.overshoot);
	const double settlingDifference = std::fabs(simulated.settling - reference.settling);

	std::printf("speed step: overshoot sim %.5f analytic %.5f, settling sim %.6f s analytic %.6f s\n", simulated.overshoot,
		reference.overshoot, simulated.settling, reference.settling);
	std::printf("speed step: largest difference %.6f rad/s (bound %.6f), peak command %.4f V\n", difference, pointwiseBound,
		trace.peakCommand);

	VHAL_CHECK(reference.settled && simulated.settled);
	VHAL_CHECK(overshootDifference <= 0.01);
	VHAL_CHECK(settlingDifference <= 2e-4);
	VHAL_CHECK(difference <= pointwiseBound);
	VHAL_CHECK(trace.peakCommand < kBusVoltage);
}


// (b) A load torque of 5 mN m applied at rest with no reference: the speed dips and returns to zero (the integrator removes the
// steady-state error). The bounds, derived before the run: the trace agrees with the analytic disturbance response within
// (Ts / 2) times its largest slope; the speed at 0.3 s is within 1e-6 rad/s of zero (the slowest pole is the mechanical one, 84.7 1/s,
// so the response at 0.3 s is about exp(-25) of its size); the command stays below the bus.
void CheckLoadStep(const SpeedDesign& design) {
	const double torque = 0.005;
	const std::size_t count = 6000;

	SpeedPi controller;
	controller.SetProportional(design.proportional).SetIntegral(design.integral);
	Drive drive;
	const Trace trace = RunSpeed(drive, controller, 0.0, torque, count);

	const Response<3> analytic = DisturbanceResponse(kRotorInertia, design.proportional, design.integral, torque);
	const std::vector<double> analyticSamples = Sample(analytic, count);
	const double pointwiseBound = 0.5 * kPeriod * LargestSlope(analytic, count);
	const double difference = LargestDifference(trace.speed, analyticSamples);

	const double dip = *std::min_element(trace.speed.begin(), trace.speed.end());
	const double analyticDip = *std::min_element(analyticSamples.begin(), analyticSamples.end());
	const double finalSpeed = trace.speed.back();

	std::printf("load step: dip sim %.6f rad/s analytic %.6f rad/s, speed at 0.3 s %.3e rad/s\n", dip, analyticDip, finalSpeed);
	std::printf("load step: largest difference %.6f rad/s (bound %.6f), peak command %.4f V\n", difference, pointwiseBound,
		trace.peakCommand);

	VHAL_CHECK(dip < 0.0);
	VHAL_CHECK(difference <= pointwiseBound);
	VHAL_CHECK(std::fabs(finalSpeed) <= 1e-6);
	VHAL_CHECK(trace.peakCommand < kBusVoltage);
}


// (c) The same speed PI on a rotor of 20 times the inertia (the gains are not re-tuned). The loop is then third order with a dominant
// complex pair (zeta about 0.39, wn about 59 rad/s) and a fast real pole. The bounds, derived before the run: the sampling moves the
// dominant pair by wn Ts / 2 = 0.0015 relative, so the overshoot agrees within 0.005 and the 2 percent settling time (about 0.18 s)
// within 0.5 ms; the trace agrees within (Ts / 2) times the largest slope; the command stays below the bus, and the speed settles.
void CheckHeavyInertia(const SpeedDesign& design) {
	const double step = 40.0;
	const std::size_t count = 12000;

	SpeedPi controller;
	controller.SetProportional(design.proportional).SetIntegral(design.integral);
	HeavyDrive drive;
	const Trace trace = RunSpeed(drive, controller, step, 0.0, count);

	const Response<4> analytic = StepResponse(kHeavyInertia, design.proportional, design.integral, step);
	const std::vector<double> analyticSamples = Sample(analytic, count);
	const double pointwiseBound = 0.5 * kPeriod * LargestSlope(analytic, count);
	const double difference = LargestDifference(trace.speed, analyticSamples);

	const StepShape simulated = ShapeOf(trace.speed, step);
	const StepShape reference = ShapeOf(analyticSamples, step);

	std::printf("heavy inertia: overshoot sim %.5f analytic %.5f, settling sim %.6f s analytic %.6f s\n", simulated.overshoot,
		reference.overshoot, simulated.settling, reference.settling);
	std::printf("heavy inertia: largest difference %.6f rad/s (bound %.6f), peak command %.4f V\n", difference, pointwiseBound,
		trace.peakCommand);

	VHAL_CHECK(reference.settled && simulated.settled);
	VHAL_CHECK(std::fabs(simulated.overshoot - reference.overshoot) <= 0.005);
	VHAL_CHECK(std::fabs(simulated.settling - reference.settling) <= 5e-4);
	VHAL_CHECK(difference <= pointwiseBound);
	VHAL_CHECK(trace.peakCommand < kBusVoltage);
}


// (d) A 300 rad/s step, which saturates the command at the bus for the first milliseconds. Bounds, derived before the run:
//   - with back-calculation (Kb = 1000 1/s) the overshoot after desaturation is at most the overshoot of the linear loop (4.60 percent)
//     plus 0.02. The integrator then holds the value the linear loop would have at the moment the output leaves the bus, so the
//     response after that moment is the linear response (the stated assumption: Kb Ts = 0.05 keeps the integrator within a few
//     percent of its tracking value);
//   - without back-calculation the overshoot is larger than with it;
//   - the command never leaves the bus.
void CheckSaturation(const SpeedDesign& design) {
	const double step = 300.0;
	const std::size_t count = 10000;

	SpeedPiBackCalculation withBackCalculation;
	withBackCalculation.SetProportional(design.proportional).SetIntegral(design.integral);
	Drive withDrive;
	const Trace protectedTrace = RunSpeed(withDrive, withBackCalculation, step, 0.0, count);

	SpeedPi withoutBackCalculation;
	withoutBackCalculation.SetProportional(design.proportional).SetIntegral(design.integral);
	Drive withoutDrive;
	const Trace windupTrace = RunSpeed(withoutDrive, withoutBackCalculation, step, 0.0, count);

	const Response<4> linear = StepResponse(kRotorInertia, design.proportional, design.integral, step);
	const StepShape linearShape = ShapeOf(Sample(linear, count), step);
	const StepShape protectedShape = ShapeOf(protectedTrace.speed, step);
	const StepShape windupShape = ShapeOf(windupTrace.speed, step);

	std::printf("saturation: overshoot with back-calculation %.5f, without %.5f, linear %.5f\n", protectedShape.overshoot,
		windupShape.overshoot, linearShape.overshoot);
	std::printf("saturation: peak command %.4f V (back-calculation), %.4f V (none)\n", protectedTrace.peakCommand,
		windupTrace.peakCommand);

	VHAL_CHECK(protectedShape.overshoot <= linearShape.overshoot + 0.02);
	VHAL_CHECK(windupShape.overshoot > protectedShape.overshoot);
	VHAL_CHECK(protectedTrace.peakCommand <= kBusVoltage + 1e-9);
	VHAL_CHECK(windupTrace.peakCommand <= kBusVoltage + 1e-9);
}


// Position loop on the two-mass shaft. The reference is 3.5 rad, more than half a turn from the start at 0: the cyclic error is
// 3.5 - 2 pi = -2.78, so the load turns the short way, backwards, and ends at 3.5 - 2 pi. Bounds, derived before the run: the outer
// P loop has the time constant 1 / 10 s, so after 2 s the error is 2.78 exp(-20), far below 1e-4 rad, and the net travel is -2.7832
// within 1e-3 rad (the 2 pi offset is exact, the simulation's error is the settling).
void CheckPositionShortWay(const SpeedDesign& design) {
	const std::size_t count = 40000;
	const double target = 3.5;

	Shaft shaft;
	PositionCascade loop;
	loop.Level<1>().SetProportional(design.proportional).SetIntegral(design.integral);
	loop.SetReference(target);

	double lowest = 0.0;
	for (std::size_t index = 0; index < count; ++index) {
		loop.Level<0>().SetFeedback(shaft.Get<Simulation::TwoMassShaft>().LoadThetaM());
		loop.Level<1>().SetFeedback(shaft.Get<Simulation::TwoMassShaft>().Speed());
		loop.Resolve();
		shaft.Get<Simulation::BrushedDc>().SetVoltageCommand(loop.Get());
		shaft.Advance(kPeriod);
		lowest = std::min(lowest, shaft.Get<Simulation::TwoMassShaft>().LoadThetaM());
	}

	const double final = shaft.Get<Simulation::TwoMassShaft>().LoadThetaM();
	const double shortWay = target - 2.0 * kPi;
	std::printf("position: final %.6f rad, short way %.6f rad, lowest %.4f rad\n", final, shortWay, lowest);

	VHAL_CHECK(std::fabs(final - shortWay) <= 1e-3);
	VHAL_CHECK(std::fabs(WrapToTurn(final - target)) <= 1e-4);
	VHAL_CHECK(lowest < 0.0);
}


}


int main() {
	const SpeedDesign design = DesignSpeedLoop(kRotorInertia, 0.7);
	std::printf("design: Kp %.6f V/(rad/s), Ki %.5f V/rad, pm %.4f 1/s, pe %.4f 1/s, wn %.4f rad/s\n", design.proportional,
		design.integral, design.mechanicalPole, design.electricalPole, design.naturalFrequency);

	CheckSpeedStep(design);
	CheckLoadStep(design);
	CheckHeavyInertia(design);
	CheckSaturation(design);
	CheckPositionShortWay(design);
	return VhalCheck::Finish("PidClosedLoop");
}
