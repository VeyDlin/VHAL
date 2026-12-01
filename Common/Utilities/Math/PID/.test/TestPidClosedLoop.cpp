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
// The state is (i, w, tau): the armature current, the speed and the load torque, with
//   L di/dt = u - R i - Kt w,    J dw/dt = Kt i - tau,    dtau/dt = 0,
// where u is the voltage command. Sign convention: tau is the load torque that opposes the rotation, so a positive tau dips the speed.
// The speed PI with Kp and Ki on the speed error is sampled at Ts = 50 us (20 kHz) and holds its command for the period (zero-order
// hold). The transfer function from the voltage to the speed is w = Kt u / D(s) with D(s) = a2 s^2 + a1 s + a0, a2 = L J, a1 = R J,
// a0 = Kt^2. Its poles are the electrical pole pe and the mechanical pole pm, with pe pm = a0 / a2 and pe + pm = a1 / a2.
//
// The speed loop's closed-loop characteristic is a2 s^3 + a1 s^2 + (a0 + Kt Kp) s + Kt Ki. With Ki = Kp pm the zero of the PI cancels the
// mechanical pole, and the characteristic is (s + pm)(a2 s^2 + a2 pe s + Kt Kp). The reference response is then the second-order system
// with wn^2 = Kt Kp / a2 and 2 zeta wn = pe, so zeta = 0.7 sets Kp = a2 wn^2 / Kt and wn = pe / 1.4 (1226 rad/s).
//
// Two references. No pointwise check compares the sampled loop with a continuous response.
//   - The continuous analytic responses (partial fractions over the roots of the denominators, by Durand-Kerner) give the overshoot and
//     the 2 percent settling time. The derivation of that response is for the linear model; the brushed model is linear, and the
//     checks confirm that the command stays inside the bus, where the linear model is the model of the simulation.
//   - The exact discrete model (the plant discretized with a zero-order hold, in double, driven by the same PI law, with the same
//     anti-windup law when a case has it) gives every trace.
//
// Exact discrete model. The state is x = (i, w, tau) and the integrator I. The plant is x(k+1) = Phi x(k) + Gamma u(k), with Phi and Gamma
// from the exponential of M Ts, M = [[F, G, 0], [0, 0, 0]] augmented by the input, F = [[-R/L, -Kt/L, 0], [Kt/J, 0, -1/J], [0, 0, 0]] and
// G = (1/L, 0, 0). The exponential is a Taylor series in double: the norm of M Ts is below 0.1, and 30 terms leave a truncation below 1e-30.
// The control law of the model is the controller's: I(k) = I(k-1) + (Ki Ts) e(k), u(k) = Kp e(k) + I(k), e(k) = r - w(k); a
// back-calculation case adds (Kb Ts) (u_saturated - u_unsaturated) to I(k) before the command is limited to the bus.
//
// Bound on the discrete trace, derived before the run. The simulation integrates each period with 4 RK4 substeps of h = Ts / 4. Write the
// plant's linear part as x' = F2 x + f(t) with F2 the 2x2 block of (i, w) and f = G u + H tau, H = (0, -1/J). The local error of one RK4
// substep is at most (nu h)^5 / 120 * exp(nu h) times the scale of the step, |x| + |f| / nu, with nu = (R + Kt) / L + Kt / J an upper bound
// of the 2-norm of F2. The per-period error injected into the state is then at most 4 l X, with l = (nu h)^5 exp(nu h) / 120 and
// X = max over the run of (|x|_inf + |f|_inf / nu). The injected errors propagate through the closed loop, whose matrix A_cl (the model's
// state (i, w, tau, I)) gives the difference d(k) = sum_{j < k} A_cl^(k-1-j) (delta_j, 0). So
//     |w_sim(k) - w_model(k)| <= 4 l X * sum_{j < N} ||A_cl^j||_inf,
// with N the number of periods. The bound uses the closed loop of the linear part. The anti-windup case is not linear: its difference
// is propagated by the same matrix in the periods where the command is inside the bus; the bound for it is the same expression, and the
// measured difference is reported beside it.
//
// Overshoot and settling, derived before the run:
//   (2) The speed step (zeta 0.7, wn 1226 rad/s). The zero-order hold and the measurement sampling act as a delay of Ts / 2 on the loop; the
//       damping moves by wn Ts / 4 = 0.0153, which moves the overshoot by about 0.6 points. The tolerance is 0.01 (overshoot) and 0.2 ms
//       (2 percent settling: the same delay and one sample). These are compared with the continuous response.
//   (3) Heavy rotor (20 J, the same gains): the dominant pair is zeta 0.373, wn 60.2 rad/s, so the sampling moves it by
//       wn Ts / 4 = 7.5e-4. The overshoot tolerance is 0.005 and the settling tolerance 0.5 ms.
// The plant is integrated with 4 RK4 substeps per period, so the integration error is far below every bound: the fastest pole,
// 1716 rad/s, times the substep 12.5 us is 0.02.


namespace {


using Complex = std::complex<double>;
using Matrix4 = std::array<std::array<double, 4>, 4>;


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


// The continuous time response of N(s) / D(s) to an impulse, from the partial fractions over the distinct roots p_k of D:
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


// The continuous response of the speed to a reference step of size step, with the PI gains: the closed loop from the reference is
// Kt (Kp s + Ki) / (a2 C(s)), times step / s.
Response<4> StepResponse(double inertia, double proportional, double integral, double step) {
	const std::array<double, 3> c = Characteristic(inertia, proportional, integral);
	const double a2 = kInductance * inertia;
	return Response<4>(
		{ 0.0, c[0], c[1], c[2] },
		{ step * kTorqueConstant * integral / a2, step * kTorqueConstant * proportional / a2, 0.0, 0.0 });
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


// The largest difference between a simulated trace and a model trace at the same samples.
double LargestDifference(const std::vector<double>& simulated, const std::vector<double>& model) {
	double largest = 0.0;
	for (std::size_t index = 0; index < simulated.size(); ++index) {
		largest = std::max(largest, std::fabs(simulated[index] - model[index]));
	}
	return largest;
}


// The 4x4 matrix product, the infinity norm (the largest row sum), and the exponential by a Taylor series (30 terms).
Matrix4 Multiply(const Matrix4& left, const Matrix4& right) {
	Matrix4 product{};
	for (std::size_t row = 0; row < 4; ++row) {
		for (std::size_t column = 0; column < 4; ++column) {
			for (std::size_t inner = 0; inner < 4; ++inner) {
				product[row][column] += left[row][inner] * right[inner][column];
			}
		}
	}
	return product;
}


double InfinityNorm(const Matrix4& matrix) {
	double largest = 0.0;
	for (std::size_t row = 0; row < 4; ++row) {
		double sum = 0.0;
		for (std::size_t column = 0; column < 4; ++column) {
			sum += std::fabs(matrix[row][column]);
		}
		largest = std::max(largest, sum);
	}
	return largest;
}


Matrix4 Exponential(const Matrix4& argument) {
	Matrix4 sum{};
	Matrix4 term{};
	for (std::size_t index = 0; index < 4; ++index) {
		sum[index][index] = 1.0;
		term[index][index] = 1.0;
	}
	for (int order = 1; order <= 30; ++order) {
		term = Multiply(term, argument);
		for (std::size_t row = 0; row < 4; ++row) {
			for (std::size_t column = 0; column < 4; ++column) {
				term[row][column] /= static_cast<double>(order);
				sum[row][column] += term[row][column];
			}
		}
	}
	return sum;
}


// The zero-order-hold discretization of the plant with the rotor inertia: x(k+1) = phi x(k) + gamma u(k), state (i, w, tau).
struct DiscretePlant {
	std::array<std::array<double, 3>, 3> phi{};
	std::array<double, 3> gamma{};
};


DiscretePlant Discretize(double inertia) {
	Matrix4 argument{};
	argument[0][0] = -kResistance / kInductance;
	argument[0][1] = -kTorqueConstant / kInductance;
	argument[0][3] = 1.0 / kInductance;
	argument[1][0] = kTorqueConstant / inertia;
	argument[1][2] = -1.0 / inertia;
	for (std::size_t row = 0; row < 4; ++row) {
		for (std::size_t column = 0; column < 4; ++column) {
			argument[row][column] *= kPeriod;
		}
	}

	const Matrix4 exponential = Exponential(argument);
	DiscretePlant plant;
	for (std::size_t row = 0; row < 3; ++row) {
		for (std::size_t column = 0; column < 3; ++column) {
			plant.phi[row][column] = exponential[row][column];
		}
		plant.gamma[row] = exponential[row][3];
	}
	return plant;
}


// The closed loop of the linear model for the difference of two traces: the state z = (i, w, tau, I) with I the integrator before the
// call, and the reference zero. e = -w, I(k) = I(k-1) - (Ki Ts) w(k), u = -(Kp + Ki Ts) w + I(k-1).
Matrix4 ClosedLoopMatrix(const DiscretePlant& plant, const SpeedDesign& design) {
	const double coefficient = design.integral * kPeriod;
	Matrix4 loop{};
	for (std::size_t row = 0; row < 3; ++row) {
		loop[row][0] = plant.phi[row][0];
		loop[row][1] = plant.phi[row][1] - plant.gamma[row] * (design.proportional + coefficient);
		loop[row][2] = plant.phi[row][2];
		loop[row][3] = plant.gamma[row];
	}
	loop[3][1] = -coefficient;
	loop[3][3] = 1.0;
	return loop;
}


// The sum over the periods j < count of the infinity norms of the powers of the closed loop.
double SumOfPowerNorms(const Matrix4& loop, std::size_t count) {
	Matrix4 power{};
	for (std::size_t index = 0; index < 4; ++index) {
		power[index][index] = 1.0;
	}
	double sum = 0.0;
	for (std::size_t index = 0; index < count; ++index) {
		sum += InfinityNorm(power);
		power = Multiply(power, loop);
	}
	return sum;
}


// The law of the speed PI in the model: an optional output limit (the bus), and an optional back-calculation with gain Kb.
struct DiscreteLaw {
	bool limited = false;
	double limit = 0.0;
	bool backCalculation = false;
	double backGain = 0.0;
};


// The trace of the exact discrete model under the controller's law: the speed of each sample before its control, the largest magnitude of
// the state and the command, and the scale X of the bound (the largest of |(i, w)|_inf + |f|_inf / nu over the run).
struct DiscreteRun {
	std::vector<double> speed;
	double scale = 0.0;
	double peakCommand = 0.0;
};


DiscreteRun RunDiscrete(const DiscretePlant& plant, const SpeedDesign& design, double inertia, double reference, double load,
	std::size_t count, const DiscreteLaw& law) {
	DiscreteRun run;
	run.speed.reserve(count);
	std::array<double, 3> state = { 0.0, 0.0, load };
	double integrator = 0.0;
	const double coefficient = design.integral * kPeriod;
	const double nu = (kResistance + kTorqueConstant) / kInductance + kTorqueConstant / inertia;

	for (std::size_t index = 0; index < count; ++index) {
		run.speed.push_back(state[1]);

		const double error = reference - state[1];
		const double proportional = design.proportional * error;
		double candidate = integrator + coefficient * error;
		if (law.backCalculation) {
			const double unsaturated = proportional + candidate;
			const double saturated = law.limited ? std::clamp(unsaturated, -law.limit, law.limit) : unsaturated;
			candidate += (law.backGain * kPeriod) * (saturated - unsaturated);
		}
		integrator = candidate;

		double command = proportional + candidate;
		if (law.limited) {
			command = std::clamp(command, -law.limit, law.limit);
		}
		run.peakCommand = std::max(run.peakCommand, std::fabs(command));

		const double forcing = (std::fabs(command) / kInductance + std::fabs(state[2]) / inertia) / nu;
		const double stateScale = std::max(std::fabs(state[0]), std::fabs(state[1]));
		run.scale = std::max(run.scale, stateScale + forcing);

		std::array<double, 3> next{};
		for (std::size_t row = 0; row < 3; ++row) {
			next[row] = plant.gamma[row] * command;
			for (std::size_t column = 0; column < 3; ++column) {
				next[row] += plant.phi[row][column] * state[column];
			}
		}
		state = next;
	}
	return run;
}


// The bound of the simulated trace against the discrete model, in rad/s (the header, bound on the discrete trace): 4 l X sum_j ||A_cl^j||.
double ClosedLoopBound(const DiscretePlant& plant, const SpeedDesign& design, double inertia, std::size_t count, double scale) {
	const double nu = (kResistance + kTorqueConstant) / kInductance + kTorqueConstant / inertia;
	const double step = kPeriod / 4.0;
	const double local = std::pow(nu * step, 5.0) / 120.0 * std::exp(nu * step);
	return 4.0 * local * scale * SumOfPowerNorms(ClosedLoopMatrix(plant, design), count);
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


// Runs the simulated speed loop: the reference and the load torque are held over the run. The speed of sample k is the state at k Ts,
// before the control of that period; the command of the period is held for it.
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


// (a) A speed step of 40 rad/s (the command stays below the 24 V bus, so the linear derivation of the continuous response applies to the
// model). Bounds:
//   - the trace agrees with the exact discrete model within the closed-loop bound (header);
//   - the overshoot agrees with the continuous second-order response within 0.01 and the 2 percent settling time within 0.2 ms;
//   - the command stays below the bus.
void CheckSpeedStep(const SpeedDesign& design) {
	const double step = 40.0;
	const std::size_t count = 400;

	SpeedPi controller;
	VHAL_CHECK(controller.SetProportional(design.proportional) == ResultStatus::ok);
	VHAL_CHECK(controller.SetIntegral(design.integral) == ResultStatus::ok);
	Drive drive;
	const Trace trace = RunSpeed(drive, controller, step, 0.0, count);

	const DiscretePlant plant = Discretize(kRotorInertia);
	const DiscreteRun model = RunDiscrete(plant, design, kRotorInertia, step, 0.0, count, DiscreteLaw{});
	const double difference = LargestDifference(trace.speed, model.speed);
	const double bound = ClosedLoopBound(plant, design, kRotorInertia, count, model.scale);

	const Response<4> continuous = StepResponse(kRotorInertia, design.proportional, design.integral, step);
	const std::vector<double> continuousSamples = Sample(continuous, count);
	const StepShape simulated = ShapeOf(trace.speed, step);
	const StepShape reference = ShapeOf(continuousSamples, step);

	std::printf("speed step: difference to the discrete model %.3e rad/s (bound %.3e), scale %.3f\n", difference, bound, model.scale);
	std::printf("speed step: overshoot sim %.5f continuous %.5f, settling sim %.6f s continuous %.6f s\n", simulated.overshoot,
		reference.overshoot, simulated.settling, reference.settling);

	VHAL_CHECK(reference.settled && simulated.settled);
	VHAL_CHECK(difference <= bound);
	VHAL_CHECK(std::fabs(simulated.overshoot - reference.overshoot) <= 0.01);
	VHAL_CHECK(std::fabs(simulated.settling - reference.settling) <= 2e-4);
	VHAL_CHECK(trace.peakCommand < kBusVoltage);
}


// (b) A load torque of 5 mN m applied at rest with no reference: the speed dips (tau > 0 opposes the rotation) and returns to zero. Bounds:
// the trace agrees with the exact discrete model within the closed-loop bound; the speed at 0.3 s is within the residual of the slowest
// mode plus the bound: the mechanical pole (84.7 1/s) decays the dip by exp(-pm 0.3) = 9.3e-12 by that time, so the residual is
// |dip| exp(-pm 0.3) (about 4e-12 rad/s) and the tolerance is that plus the closed-loop bound. The command stays below the bus.
void CheckLoadStep(const SpeedDesign& design) {
	const double torque = 0.005;
	const std::size_t count = 6000;

	SpeedPi controller;
	VHAL_CHECK(controller.SetProportional(design.proportional) == ResultStatus::ok);
	VHAL_CHECK(controller.SetIntegral(design.integral) == ResultStatus::ok);
	Drive drive;
	const Trace trace = RunSpeed(drive, controller, 0.0, torque, count);

	const DiscretePlant plant = Discretize(kRotorInertia);
	const DiscreteRun model = RunDiscrete(plant, design, kRotorInertia, 0.0, torque, count, DiscreteLaw{});
	const double difference = LargestDifference(trace.speed, model.speed);
	const double bound = ClosedLoopBound(plant, design, kRotorInertia, count, model.scale);

	const double dip = *std::min_element(trace.speed.begin(), trace.speed.end());
	const double finalSpeed = trace.speed.back();
	const double residual = std::fabs(dip) * std::exp(-design.mechanicalPole * static_cast<double>(count) * kPeriod);
	const double finalTolerance = residual + bound;

	std::printf("load step: dip %.6f rad/s, speed at 0.3 s %.3e rad/s (tolerance %.3e)\n", dip, finalSpeed, finalTolerance);
	std::printf("load step: difference to the discrete model %.3e rad/s (bound %.3e), peak command %.4f V\n", difference, bound,
		trace.peakCommand);

	VHAL_CHECK(dip < 0.0);
	VHAL_CHECK(difference <= bound);
	VHAL_CHECK(std::fabs(finalSpeed) <= finalTolerance);
	VHAL_CHECK(trace.peakCommand < kBusVoltage);
}


// (c) The same speed PI on a rotor of 20 times the inertia (the gains are not re-tuned). The loop is then third order with a dominant
// complex pair (zeta 0.373, wn 60.2 rad/s) and a fast real pole. Bounds: the trace agrees with the exact discrete model within the
// closed-loop bound; the overshoot agrees with the continuous response within 0.005 and the 2 percent settling time within 0.5 ms (the
// sampling shifts the dominant pair by wn Ts / 4 = 7.5e-4); the command stays below the bus.
void CheckHeavyInertia(const SpeedDesign& design) {
	const double step = 40.0;
	const std::size_t count = 12000;

	SpeedPi controller;
	VHAL_CHECK(controller.SetProportional(design.proportional) == ResultStatus::ok);
	VHAL_CHECK(controller.SetIntegral(design.integral) == ResultStatus::ok);
	HeavyDrive drive;
	const Trace trace = RunSpeed(drive, controller, step, 0.0, count);

	const DiscretePlant plant = Discretize(kHeavyInertia);
	const DiscreteRun model = RunDiscrete(plant, design, kHeavyInertia, step, 0.0, count, DiscreteLaw{});
	const double difference = LargestDifference(trace.speed, model.speed);
	const double bound = ClosedLoopBound(plant, design, kHeavyInertia, count, model.scale);

	const Response<4> continuous = StepResponse(kHeavyInertia, design.proportional, design.integral, step);
	const std::vector<double> continuousSamples = Sample(continuous, count);
	const StepShape simulated = ShapeOf(trace.speed, step);
	const StepShape reference = ShapeOf(continuousSamples, step);

	std::printf("heavy inertia: difference to the discrete model %.3e rad/s (bound %.3e), scale %.3f\n", difference, bound, model.scale);
	std::printf("heavy inertia: overshoot sim %.5f continuous %.5f, settling sim %.6f s continuous %.6f s\n", simulated.overshoot,
		reference.overshoot, simulated.settling, reference.settling);

	VHAL_CHECK(reference.settled && simulated.settled);
	VHAL_CHECK(difference <= bound);
	VHAL_CHECK(std::fabs(simulated.overshoot - reference.overshoot) <= 0.005);
	VHAL_CHECK(std::fabs(simulated.settling - reference.settling) <= 5e-4);
	VHAL_CHECK(trace.peakCommand < kBusVoltage);
}


// (d) A 300 rad/s step, which saturates the command at the bus for the first milliseconds. The model is the discrete law with the bus limit
// and the back-calculation (Kb = 1000 1/s). Bounds: the simulated trace agrees with that model within the closed-loop bound (the same
// expression, with the scale of the saturated run; the saturated segments are not linear, and the difference is reported beside the
// bound); the plain PI (no back-calculation) overshoots more than the protected one; the command never leaves the bus.
void CheckSaturation(const SpeedDesign& design) {
	const double step = 300.0;
	const std::size_t count = 10000;
	const DiscreteLaw law{ true, kBusVoltage, true, 1000.0 };

	SpeedPiBackCalculation withBackCalculation;
	VHAL_CHECK(withBackCalculation.SetProportional(design.proportional) == ResultStatus::ok);
	VHAL_CHECK(withBackCalculation.SetIntegral(design.integral) == ResultStatus::ok);
	Drive withDrive;
	const Trace protectedTrace = RunSpeed(withDrive, withBackCalculation, step, 0.0, count);

	SpeedPi withoutBackCalculation;
	VHAL_CHECK(withoutBackCalculation.SetProportional(design.proportional) == ResultStatus::ok);
	VHAL_CHECK(withoutBackCalculation.SetIntegral(design.integral) == ResultStatus::ok);
	Drive withoutDrive;
	const Trace windupTrace = RunSpeed(withoutDrive, withoutBackCalculation, step, 0.0, count);

	const DiscretePlant plant = Discretize(kRotorInertia);
	const DiscreteRun model = RunDiscrete(plant, design, kRotorInertia, step, 0.0, count, law);
	const double difference = LargestDifference(protectedTrace.speed, model.speed);
	const double bound = ClosedLoopBound(plant, design, kRotorInertia, count, model.scale);

	const StepShape protectedShape = ShapeOf(protectedTrace.speed, step);
	const StepShape windupShape = ShapeOf(windupTrace.speed, step);

	std::printf("saturation: difference to the discrete law with anti-windup %.3e rad/s (bound %.3e), scale %.3f\n", difference, bound,
		model.scale);
	std::printf("saturation: overshoot with back-calculation %.5f, without %.5f\n", protectedShape.overshoot, windupShape.overshoot);
	std::printf("saturation: peak command %.4f V (back-calculation), %.4f V (none)\n", protectedTrace.peakCommand,
		windupTrace.peakCommand);

	VHAL_CHECK(difference <= bound);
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
	VHAL_CHECK(loop.Level<1>().SetProportional(design.proportional) == ResultStatus::ok);
	VHAL_CHECK(loop.Level<1>().SetIntegral(design.integral) == ResultStatus::ok);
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
