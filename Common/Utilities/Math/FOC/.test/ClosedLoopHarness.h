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
#include <cstdio>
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
// The alpha-beta to dq map is the Park transform, and the phase transforms are those of the sensor block (Simulation/Sensors/CurrentSense.h,
// Krause et al.): the plant's own
// phase voltages are the inverse of its own phase currents, so a loop that is right about the phases is right about the plant.
//
// Per-unit scaling (the loop's numbers). The bus is Vbus = 24 V, so a duty is per unit of Vbus and the dq voltages are per unit of Vbus.
// The currents are per unit of CurrentBase = 10 A. The electrical angle is in turns, the speed of the speed loop in electrical turns per
// speed period (2 ms, 40 ticks), and the position in mechanical turns. The gains of the controllers are the continuous gains divided by
// the scaling that the loop applies:
//   current PI:   Kp = L wc CurrentBase / Vbus,  Ki = R wc CurrentBase / Vbus            (wc = 2 pi 50 rad/s)
//   speed PI:     Kp = Kp_w K_c / CurrentBase,   Ki = Ki_w K_c / CurrentBase,  K_c = 2 pi (500 Hz) / pole pairs (rad/s per turn/period)
// The decoupling of the current loop takes Ld and Lq multiplied by CurrentBase, so its coefficients are per unit of the scaled current.
// Every controller gain and every coefficient is below 128, the largest value of IQ<24> (the integer part of the Q24 range), so the same gains
// run in float, double and IQ<24, 64>. The double run is the reference; float and IQ runs use the same numbers rounded to their type.
//
// The exact discrete model of the loops (ClosedLoop::QLoop, the q plant held over each tick, and the bounds of the terms that the model does
// not have) is in ClosedLoopModel.h. The model is discrete: a continuous approximation of the loop has an error of order (w T)^2, which has no
// derived bound here.
//
// Not in the scenarios. The open-loop start followed by a switch to the absolute sensor is not built: the builder takes one angle source
// (AbsoluteSensor, ResolverAngle or OpenLoop), and the plant of this harness gives one shaft angle. The sensed phase currents are ideal
// in every scenario: the sense has no offset and no gain error, so the loop's CurrentSense calibration is the identity.
namespace ClosedLoop {


using Complex = std::complex<double>;


constexpr double pi = std::numbers::pi;
constexpr double busVolts = 24.0;
constexpr double tickRate = 20000.0;
constexpr double tickTime = 1.0 / tickRate;
constexpr double currentBase = 10.0;
constexpr std::uint32_t polePairs = static_cast<std::uint32_t>(Simulation::MaxonEc45Flat251601::PolePairs);
constexpr double resistance = Simulation::MaxonEc45Flat251601::StatorResistance;
constexpr double inductance = Simulation::MaxonEc45Flat251601::StatorInductance;
constexpr double flux = Simulation::MaxonEc45Flat251601::FluxLinkage;
constexpr double rotorInertia = Simulation::MaxonEc45Flat251601::RotorInertia;
constexpr std::uint32_t speedRatio = 40;
constexpr double speedRate = tickRate / static_cast<double>(speedRatio);
constexpr double speedPeriod = 1.0 / speedRate;


// The loop's gains for the scaled units, from the continuous gains of a rotor inertia: the proportional gain 2 zeta wn J / Kt and the integral
// gain wn^2 J / Kt, with the torque constant Kt = 1.5 p psi, the natural frequency wn = 2 pi 8 Hz and the damping ratio zeta = 0.7. The
// gains are the ones of the speed step, and the scenarios run them on the other inertias unchanged.
constexpr double speedNaturalFrequency = 2.0 * pi * 8.0;
constexpr double speedDamping = 0.7;
constexpr double torqueGain = 1.5 * static_cast<double>(polePairs) * flux;


constexpr double LoopSpeedScale() {
	return 2.0 * pi * speedRate / static_cast<double>(polePairs) / currentBase;
}


constexpr float LoopSpeedProportional() {
	return static_cast<float>(2.0 * speedDamping * speedNaturalFrequency * rotorInertia / torqueGain * LoopSpeedScale());
}


constexpr float LoopSpeedIntegral() {
	return static_cast<float>(speedNaturalFrequency * speedNaturalFrequency * rotorInertia / torqueGain * LoopSpeedScale());
}


constexpr float LoopCurrentProportional() {
	return static_cast<float>(inductance * 2.0 * pi * 50.0 * currentBase / busVolts);
}


constexpr float LoopCurrentIntegral() {
	return static_cast<float>(resistance * 2.0 * pi * 50.0 * currentBase / busVolts);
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


// The metrics of a step response on a grid of the given sample time: the overshoot as a fraction of the reference, the 10 to 90 percent rise
// time, and the 2 percent settling time (the last sample outside the band, plus one sample).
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


// The speed loop of a current loop with the decoupling, the position loop and the field weakening, each in the number type T: the same
// controllers in every scenario, and the outer loop differs.
template<typename T>
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(LoopCurrentProportional())
		.Integral(LoopCurrentIntegral())
		.OutputLimits(-1.0f, 1.0f)
		.IntegratorLimits(-1.0f, 1.0f)
		.Tracking()
		.FixedRate(20000);
}>;


template<typename T>
using SpeedPid = PID::Controller<+[] {
	return PID::Builder<T>()
		.Proportional(LoopSpeedProportional())
		.Integral(LoopSpeedIntegral())
		.OutputLimits(-1.0f, 1.0f)
		.IntegratorLimits(-1.0f, 1.0f)
		.Tracking()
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
