#pragma once
#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Simulation/Electrical/Inverter.h>
#include <Utilities/Math/Simulation/Mechanics/Loads.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h>
#include <Utilities/Math/Simulation/Motors/Pmsm.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Simulation/Sensors/CurrentSense.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <type_traits>
#include <vector>


// Closed-loop harness of the FOC host tests. The plant is a Simulation::Plant of the sourced maxon EC 45 flat 251601 set (25 C, 24 V):
// a surface PMSM (Ld = Lq = Ls), its rotor, the average inverter, the phase-current sense and a constant load, all built with
// PlantBuilder<double>. Nothing here models the motor by hand.
//
// Each tick of the loop (20 kHz, Ts = 50 us):
//   1. the loop reads the shaft angle (AbsoluteSensor, in turns: thetaM / 2 pi) and the two phase currents of the plant, in per-unit
//      currents (ampere / CurrentBase), as the loop's CurrentSense takes them;
//   2. the loop returns three duties d in [0, 1]; the phase voltages are (d - 1/2) Vbus, the stationary voltages alpha = va and
//      beta = (va + 2 vb) / sqrt3, and the dq voltages are the inverse Park transformation at the motor's electrical angle thetaE;
//   3. the dq voltages are the Pmsm command, and the plant advances by Ts (the duties are held for the tick).
// The dq and phase transforms are the ones of the sensor block (Simulation/Sensors/CurrentSense.h, Krause et al.): the plant's own
// phase voltages are the inverse of its own phase currents, so a loop that is right about the phases is right about the plant.
//
// Per-unit scaling (the loop's numbers). The bus is Vbus = 24 V, so a duty is per unit of Vbus and the dq voltages are per unit of Vbus.
// The currents are per unit of CurrentBase = 10 A. The electrical angle is in turns, the speed of the speed loop in electrical turns per
// speed period (2 ms, 40 ticks), and the position in mechanical turns. The gains of the controllers are the continuous gains divided by
// the scaling that the loop applies:
//   current PI:   Kp = L wc CurrentBase / Vbus,  Ki = R wc CurrentBase / Vbus            (wc = 2 pi 50 rad/s)
//   speed PI:     Kp = Kp_w K_c / CurrentBase,   Ki = Ki_w K_c / CurrentBase,  K_c = 2 pi (500 Hz) / pole pairs (rad/s per turn/period)
// The decoupling of the current loop takes Ld and Lq multiplied by CurrentBase, so its coefficients are per unit of the scaled current:
// the d term is w Lq iq A, which is w Lq CurrentBase iq_pu, and the flux term w psi is unscaled. Every controller gain and every
// coefficient is below 128, the largest value of IQ<24> (the integer part of the Q24 range), so the same gains run in float, double
// and IQ<24, 64>. The double run is the reference; float and IQ runs use the same numbers rounded to their type.
//
// Analytic model (the closed-loop model of the speed loop, continuous, in SI units). The speed PI is the positional PI of the
// controller: I(k) = I(k-1) + Ki T e(k), u(k) = Kp e(k) + I(k), T the speed period. The backward Euler integrator is, to first order in
// s T, the continuous term Ki / s plus Ki T / 2, so the model's proportional gain is Kp' = Kp + Ki T / 2. The speed loop has a delay T:
// half a period from the measurement (the angle change is summed over the period) and half from the hold of the reference. It is
// modelled by the first-order Pade approximation (1 - s T / 2) / (1 + s T / 2), which matches e^(-sT) in phase to first order. The
// current loop is the first-order lag 1 / (1 + s / wc) (the PI zero cancels the winding pole, Ki / Kp = R / L, and the decoupling
// removes the back-EMF). The plant is J s omega = Kt iq - tau_load with Kt = 1.5 p psi (the dq torque per ampere of iq). With
//   P(s) = (1 + s T / 2)(1 + s / wc) = 1 + p1 s + p2 s^2,   Q(s) = Kt (Kp' s + Ki)(1 - s T / 2) = q0 + q1 s + q2 s^2,
// the characteristic polynomial is char(s) = J s^2 P(s) + Q(s) = c0 + c1 s + c2 s^2 + c3 s^3 + c4 s^4, c4 = J p2, c3 = J p1,
// c2 = J + q2, c1 = q1, c0 = q0. The responses (zero initial state) are
//   speed to a reference step r:    omega(s) = r Q(s) / (s char(s))
//   speed to a load torque step T_L: omega(s) = -T_L P(s) / char(s)
//   position to a reference step x:  theta(s) = x Kp Q(s) / (s (s char(s) + Kp Q(s)))   (position PI of gain Kp, outer loop)
// The inverse transforms are the partial fractions over the roots of the monic denominator (Durand-Kerner), in ClosedLoop::Response.
//
// Not in the scenarios. The open-loop start followed by a switch to the absolute sensor is not built: the builder takes one angle source
// (AbsoluteSensor, ResolverAngle or OpenLoop), and the plant of this harness gives one shaft angle. The sensed phase currents are ideal
// in every scenario: the sense has no offset and no gain error, so the loop's CurrentSense calibration is the identity.
//
// Uncertainty box. The model is not exact: the sampled loops differ from the continuous ones by terms of order (wT)^2 and (wc Ts)^2.
// The neglected part is covered by a box, derived from the model before the run: the metrics of the model at the corners of
// T in [T/2, 3T/2] and wc in [0.95 wc, 1.05 wc] are computed, and the tolerance of each metric is the largest distance from the
// nominal model's metric, plus one sample of the trace grid (the sim is compared on that grid). A run is checked against the nominal
// model within that tolerance; a tolerance is never set from a run.
namespace ClosedLoop {


using Complex = std::complex<double>;


constexpr double pi = std::numbers::pi;
constexpr double busVolts = 24.0;
constexpr double tickRate = 20000.0;
constexpr double tickTime = 1.0 / tickRate;
constexpr double currentBase = 10.0;
constexpr std::uint32_t polePairs = 8;
constexpr double resistance = Simulation::MaxonEc45Flat251601::StatorResistance;
constexpr double inductance = Simulation::MaxonEc45Flat251601::StatorInductance;
constexpr double flux = Simulation::MaxonEc45Flat251601::FluxLinkage;
constexpr double rotorInertia = Simulation::MaxonEc45Flat251601::RotorInertia;
constexpr double torqueGain = 1.5 * static_cast<double>(polePairs) * flux;
constexpr std::uint32_t speedRatio = 40;
constexpr double speedRate = tickRate / static_cast<double>(speedRatio);
constexpr double speedPeriod = 1.0 / speedRate;
constexpr double currentCorner = 2.0 * pi * 50.0;
constexpr double speedCorner = 2.0 * pi * 8.0;
constexpr double dampingRatio = 0.7;
constexpr double rpmToRad = 2.0 * pi / 60.0;


// The continuous gains of the speed loop design for an inertia (A per rad/s, A per rad/s s): Kp = 2 zeta wn J / Kt, Ki = wn^2 J / Kt.
struct SpeedGains {
	double proportional = 0.0;
	double integral = 0.0;
};


constexpr SpeedGains DesignSpeedGains(double inertia) {
	SpeedGains gains;
	gains.proportional = 2.0 * dampingRatio * speedCorner * inertia / torqueGain;
	gains.integral = speedCorner * speedCorner * inertia / torqueGain;
	return gains;
}


// The loop's gains for the scaled units: the speed gains times K_c / CurrentBase, and the current gains per unit.
constexpr double LoopSpeedScale() {
	return 2.0 * pi * speedRate / static_cast<double>(polePairs) / currentBase;
}


// The gains as the builder takes them: a float, which the IQ builder requires (RealFrom of a float only).
constexpr float LoopSpeedProportional() {
	return static_cast<float>(DesignSpeedGains(rotorInertia).proportional * LoopSpeedScale());
}


constexpr float LoopSpeedIntegral() {
	return static_cast<float>(DesignSpeedGains(rotorInertia).integral * LoopSpeedScale());
}


constexpr float LoopCurrentProportional() {
	return static_cast<float>(inductance * currentCorner * currentBase / busVolts);
}


constexpr float LoopCurrentIntegral() {
	return static_cast<float>(resistance * currentCorner * currentBase / busVolts);
}


// The plants: the nominal rotor and the rotor of twenty times the inertia. Both carry the constant load and the sensors.
using Plant = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Pmsm>(Simulation::Pmsm<double>::Parameters{ resistance, inductance, inductance, flux, polePairs })
		.Add<Simulation::Rotor>()
			.Inertia(rotorInertia)
		.Add<Simulation::ConstantLoad>()
		.Add<Simulation::Inverter>()
			.DcBus(busVolts)
		.Add<Simulation::CurrentSense>()
		.Substeps(4);
}>;


using HeavyPlant = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Pmsm>(Simulation::Pmsm<double>::Parameters{ resistance, inductance, inductance, flux, polePairs })
		.Add<Simulation::Rotor>()
			.Inertia(20.0 * rotorInertia)
		.Add<Simulation::ConstantLoad>()
		.Add<Simulation::Inverter>()
			.DcBus(busVolts)
		.Add<Simulation::CurrentSense>()
		.Substeps(4);
}>;


// A double converted to the loop's number type at run time. The value must fit the type's range (NumberRange<T>::maxAbs): a value beyond
// it would saturate in the conversion, so the check fails the test, with the value and the name of the quantity, and the conversion
// is not made silently. A NaN fails the check too.
template<typename T>
T Checked(double value, const char* name) {
	const double limit = NumberRange<T>::maxAbs;
	if (!(std::fabs(value) <= limit)) {
		char message[200];
		std::snprintf(message, sizeof(message), "%s = %.9g is beyond the range %.9g of the number type", name, value, limit);
		FOCCheck::Expect(false, message, __LINE__);
	}
	return FOCCheck::FromDouble<T>(value);
}


// The value of a speed reference as the setter of the loop takes it: a float for an IQ loop (IQ.h: no double on an IQ run-time path), and
// the loop's own type otherwise.
template<typename T = double>
using SetterValue = std::conditional_t<IQType<T>, float, T>;


// One tick of the loop on the plant: the loop reads the plant's shaft angle and phase currents, its duties become the dq voltage of the
// motor, and the plant advances by one tick. The loop is any FOC::Loop whose builder has AbsoluteSensor, CurrentSense and SinePwm.
// The mechanical angle is wrapped to [0, 1) turns before it is converted: an absolute sensor reads one turn, and an IQ<24, 64> holds
// +-128 turns, so an unwrapped angle would saturate after 128 turns of rotation.
template<typename PlantType, typename LoopType>
void Tick(PlantType& plant, LoopType& loop) {
	using T = typename LoopType::ValueType;
	const Simulation::Rotor<double>& rotor = plant.template Get<Simulation::Rotor>();
	const Simulation::CurrentSense<double>& sense = plant.template Get<Simulation::CurrentSense>();

	double mechanicalTurns = rotor.ThetaM() / (2.0 * pi);
	mechanicalTurns -= std::floor(mechanicalTurns);
	loop.SetMechanicalAngle(Checked<T>(mechanicalTurns, "mechanical angle (turns)"))
		.SetPhaseCurrents(Checked<T>(sense.PhaseA() / currentBase, "phase current A (per unit)"),
			Checked<T>(sense.PhaseB() / currentBase, "phase current B (per unit)"))
		.Resolve();

	const typename LoopType::Out out = loop.Get();
	const double va = (FOCCheck::ToDouble(out.duty[0]) - 0.5) * busVolts;
	const double vb = (FOCCheck::ToDouble(out.duty[1]) - 0.5) * busVolts;
	const double theta = plant.template Get<Simulation::Pmsm>().ThetaE();
	const double alpha = va;
	const double beta = (va + 2.0 * vb) / std::sqrt(3.0);

	Simulation::Pmsm<double>& motor = plant.template Get<Simulation::Pmsm>();
	motor.SetVoltageCommand(alpha * std::cos(theta) + beta * std::sin(theta), -alpha * std::sin(theta) + beta * std::cos(theta));
	plant.Advance(tickTime);
}


// Roots of the monic polynomial s^N + sum lower[i] s^i by Durand-Kerner iteration.
inline std::vector<Complex> Roots(const std::vector<double>& lower) {
	const std::size_t order = lower.size();
	double bound = 1.0;
	for (double coefficient : lower) {
		bound += std::fabs(coefficient);
	}

	std::vector<Complex> roots(order);
	const Complex seed(0.4, 0.9);
	Complex start(1.0, 0.0);
	for (std::size_t index = 0; index < order; index++) {
		roots[index] = start * bound;
		start *= seed;
	}

	for (int iteration = 0; iteration < 20000; iteration++) {
		double largestStep = 0.0;
		for (std::size_t index = 0; index < order; index++) {
			Complex value(1.0, 0.0);
			for (std::size_t power = order; power-- > 0;) {
				value = value * roots[index] + lower[power];
			}
			Complex divisor(1.0, 0.0);
			for (std::size_t other = 0; other < order; other++) {
				if (other != index) {
					divisor *= roots[index] - roots[other];
				}
			}
			const Complex step = value / divisor;
			roots[index] -= step;
			largestStep = std::max(largestStep, std::abs(step));
		}
		if (largestStep <= 1e-13 * bound) {
			break;
		}
	}
	return roots;
}


// The inverse Laplace transform of N(s) / D(s) for a monic D of degree n = lower.size() and N of degree below n (numerator has n entries).
// At(t) is the response to the transform at time t >= 0, from the partial fractions over the distinct roots p_k: sum N(p_k) / D'(p_k) e^(p_k t).
class Response {
public:
	Response(const std::vector<double>& denominator, const std::vector<double>& numerator) : roots(Roots(denominator)) {
		const std::size_t order = roots.size();
		weights.resize(order);
		for (std::size_t index = 0; index < order; index++) {
			Complex value(0.0, 0.0);
			for (std::size_t power = order; power-- > 0;) {
				value = value * roots[index] + numerator[power];
			}
			Complex divisor(1.0, 0.0);
			for (std::size_t other = 0; other < order; other++) {
				if (other != index) {
					divisor *= roots[index] - roots[other];
				}
			}
			weights[index] = value / divisor;
		}
	}


	double At(double time) const {
		Complex sum(0.0, 0.0);
		for (std::size_t index = 0; index < roots.size(); index++) {
			sum += weights[index] * std::exp(roots[index] * time);
		}
		return sum.real();
	}


	// The largest real part of a pole: negative when the model is stable.
	double LargestRealPart() const {
		double largest = -1e300;
		for (const Complex& root : roots) {
			largest = std::max(largest, root.real());
		}
		return largest;
	}


	// The smallest decay rate among the poles (the least negative real part, as a positive number).
	double SlowestDecay() const {
		double slowest = 1e300;
		for (const Complex& root : roots) {
			slowest = std::min(slowest, -root.real());
		}
		return slowest;
	}


private:
	std::vector<Complex> roots;
	std::vector<Complex> weights;
};


// A speed loop of the model: the inertia, the proportional and integral gains as the controller is set (before the sampling term), the
// total delay of the loop, and the corner of the current loop.
struct SpeedModel {
	double inertia = 0.0;
	double proportional = 0.0;
	double integral = 0.0;
	double delay = 0.0;
	double corner = 0.0;
};


// The coefficients of P(s), and of Q(s) with the sampling term of the integrator.
struct ModelPolynomials {
	double p1 = 0.0;
	double p2 = 0.0;
	double q0 = 0.0;
	double q1 = 0.0;
	double q2 = 0.0;
	double c4 = 0.0;
};


inline ModelPolynomials Polynomials(const SpeedModel& model) {
	const double effectiveProportional = model.proportional + model.integral * model.delay / 2.0;
	ModelPolynomials polynomials;
	polynomials.p1 = model.delay / 2.0 + 1.0 / model.corner;
	polynomials.p2 = model.delay / (2.0 * model.corner);
	polynomials.q0 = torqueGain * model.integral;
	polynomials.q1 = torqueGain * (effectiveProportional - model.integral * model.delay / 2.0);
	polynomials.q2 = -torqueGain * effectiveProportional * model.delay / 2.0;
	polynomials.c4 = model.inertia * polynomials.p2;
	return polynomials;
}


// The monic characteristic polynomial, lower coefficients c0..c3 of s^4 + c3 s^3 + ... (after dividing by c4).
inline std::vector<double> Characteristic(const SpeedModel& model) {
	const ModelPolynomials poly = Polynomials(model);
	const double c3 = model.inertia * poly.p1;
	const double c2 = model.inertia + poly.q2;
	return { poly.q0 / poly.c4, poly.q1 / poly.c4, c2 / poly.c4, c3 / poly.c4 };
}


// The speed response to a reference step of size r (rad/s).
inline Response SpeedStepResponse(const SpeedModel& model, double reference) {
	const ModelPolynomials poly = Polynomials(model);
	const std::vector<double> characteristic = Characteristic(model);
	const std::vector<double> denominator = { 0.0, characteristic[0], characteristic[1], characteristic[2], characteristic[3] };
	return Response(denominator, { reference * poly.q0 / poly.c4, reference * poly.q1 / poly.c4, reference * poly.q2 / poly.c4, 0.0, 0.0 });
}


// The speed response to a load torque step tau (N m), with the reference at zero: the speed deviation.
inline Response LoadStepResponse(const SpeedModel& model, double torque) {
	const ModelPolynomials poly = Polynomials(model);
	return Response(Characteristic(model), { -torque / poly.c4, -torque * poly.p1 / poly.c4, -torque * poly.p2 / poly.c4, 0.0 });
}


// The position response to a reference step of size x (turns), for a position PI of gain kp (1/s) on the speed loop above.
inline Response PositionStepResponse(const SpeedModel& model, double kp, double reference) {
	const ModelPolynomials poly = Polynomials(model);
	const std::vector<double> characteristic = Characteristic(model);
	// s char(s) + kp Q(s), over c4: degree 5, monic.
	const std::vector<double> loop = {
		kp * poly.q0 / poly.c4,
		characteristic[0] + kp * poly.q1 / poly.c4,
		characteristic[1] + kp * poly.q2 / poly.c4,
		characteristic[2],
		characteristic[3],
	};
	// theta(s) = x kp Q(s) / (s (s char + kp Q)), with the s factor of the step: degree 6, monic.
	const std::vector<double> denominator = { 0.0, loop[0], loop[1], loop[2], loop[3], loop[4] };
	return Response(denominator, { reference * kp * poly.q0 / poly.c4, reference * kp * poly.q1 / poly.c4, reference * kp * poly.q2 / poly.c4, 0.0, 0.0, 0.0 });
}


// The metrics of a step response on a grid of the given sample time: the overshoot as a fraction of the reference, the 10 to 90 percent
// rise time, and the 2 percent settling time (the last sample outside the band, plus one sample).
struct StepMetrics {
	double overshoot = 0.0;
	double rise = 0.0;
	double settling = 0.0;
	bool settled = false;
};


inline StepMetrics Measure(const std::vector<double>& trace, double reference, double sampleTime) {
	StepMetrics metrics;
	double peak = trace.front();
	std::size_t first10 = trace.size();
	std::size_t first90 = trace.size();
	std::size_t lastOutside = 0;
	for (std::size_t index = 0; index < trace.size(); index++) {
		peak = std::max(peak, trace[index]);
		if (first10 == trace.size() && trace[index] >= 0.1 * reference) {
			first10 = index;
		}
		if (first90 == trace.size() && trace[index] >= 0.9 * reference) {
			first90 = index;
		}
		if (std::fabs(trace[index] - reference) > 0.02 * reference) {
			lastOutside = index;
		}
	}
	metrics.overshoot = (peak - reference) / reference;
	if (first10 < trace.size() && first90 < trace.size()) {
		metrics.rise = static_cast<double>(first90 - first10) * sampleTime;
	}
	metrics.settling = static_cast<double>(lastOutside + 1) * sampleTime;
	metrics.settled = lastOutside + 1 < trace.size();
	return metrics;
}


// The model's trace of a response on the grid of count samples, sample k at k sampleTime.
inline std::vector<double> Trace(const Response& response, std::size_t count, double sampleTime) {
	std::vector<double> trace;
	trace.reserve(count);
	for (std::size_t index = 0; index < count; index++) {
		trace.push_back(response.At(static_cast<double>(index) * sampleTime));
	}
	return trace;
}


// The tolerance of the step metrics of a model: the largest distance from the nominal model's metrics over the corners of the box
// (delay in [T/2, 3T/2], current corner in [0.95, 1.05] wc), plus one sample of the grid for the rise and the settling.
struct StepTolerance {
	double overshoot = 0.0;
	double rise = 0.0;
	double settling = 0.0;
};


inline StepTolerance BoxTolerance(const SpeedModel& nominal, double reference, double sampleTime, std::size_t count) {
	const StepMetrics center = Measure(Trace(SpeedStepResponse(nominal, reference), count, sampleTime), reference, sampleTime);
	StepTolerance tolerance;
	tolerance.rise = sampleTime;
	tolerance.settling = sampleTime;
	for (double delayFactor : { 0.5, 1.5 }) {
		for (double cornerFactor : { 0.95, 1.05 }) {
			SpeedModel corner = nominal;
			corner.delay = nominal.delay * delayFactor;
			corner.corner = nominal.corner * cornerFactor;
			const StepMetrics metrics = Measure(Trace(SpeedStepResponse(corner, reference), count, sampleTime), reference, sampleTime);
			tolerance.overshoot = std::max(tolerance.overshoot, std::fabs(metrics.overshoot - center.overshoot));
			tolerance.rise = std::max(tolerance.rise, sampleTime + std::fabs(metrics.rise - center.rise));
			tolerance.settling = std::max(tolerance.settling, sampleTime + std::fabs(metrics.settling - center.settling));
		}
	}
	return tolerance;
}


// The controllers of the loops, each a PID::Controller of the loop's number type. The current PIs run at the tick, the speed PI at the
// speed period (500 Hz), the position PI at 100 Hz. The limits are per unit of the scaled currents and of the turns per second.
template<typename T>
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(LoopCurrentProportional())
		.Integral(LoopCurrentIntegral())
		.OutputLimits(-1.0f, 1.0f)
		.IntegratorLimits(-1.0f, 1.0f)
		.FixedRate(20000);
}>;


template<typename T>
using SpeedPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(LoopSpeedProportional())
		.Integral(LoopSpeedIntegral())
		.OutputLimits(-1.0f, 1.0f)
		.IntegratorLimits(-1.0f, 1.0f)
		.FixedRate(500);
}>;


template<typename T>
using PositionPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(10.0f)
		.CyclicInput(0.0f, 1.0f)
		.OutputLimits(-5.0f, 5.0f)
		.FixedRate(100);
}>;


// The loops of the scenarios. Each is a FOC loop of the number type T with the same current loop, the decoupling of the set and the sine
// PWM; the outer loop differs. The speed loop runs every 40 ticks, the position loop every 200 ticks.
template<typename T>
using SpeedLoopOf = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>()
		.AbsoluteSensor(polePairs)
		.CurrentSense()
		.template CurrentLoop<CurrentPid<T>, CurrentPid<T>>()
		.Decoupling(inductance * currentBase, inductance * currentBase, flux, tickRate, busVolts)
		.template SpeedLoop<SpeedPid<T>>(speedRatio)
		.SinePwm();
}>;


template<typename T>
using PositionLoopOf = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>()
		.AbsoluteSensor(polePairs)
		.CurrentSense()
		.template CurrentLoop<CurrentPid<T>, CurrentPid<T>>()
		.Decoupling(inductance * currentBase, inductance * currentBase, flux, tickRate, busVolts)
		.template Position<PositionPid<T>>(200)
		.template SpeedLoop<SpeedPid<T>>(speedRatio)
		.SinePwm();
}>;


template<typename T>
using FieldLoopOf = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>()
		.AbsoluteSensor(polePairs)
		.CurrentSense()
		.template CurrentLoop<CurrentPid<T>, CurrentPid<T>>()
		.Decoupling(inductance * currentBase, inductance * currentBase, flux, tickRate, busVolts)
		.FieldWeakening()
		.template SpeedLoop<SpeedPid<T>>(speedRatio)
		.SinePwm();
}>;


// The mechanical speed (rad/s) as the electrical turns per second that SetSpeedReference takes, in the setter's type for the loop T.
template<typename T = double>
SetterValue<T> ElectricalTurnsPerSecond(double mechanicalRadPerSecond) {
	return static_cast<SetterValue<T>>(mechanicalRadPerSecond * static_cast<double>(polePairs) / (2.0 * pi));
}


}
