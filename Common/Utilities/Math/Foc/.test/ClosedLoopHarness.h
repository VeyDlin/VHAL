#pragma once
#include "FOCCheck.h"
#include <Utilities/Math/Foc/Loop.h>
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Math/Simulation/Electrical/Inverter.h>
#include <Utilities/Math/Simulation/Mechanics/Loads.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h>
#include <Utilities/Math/Simulation/Motors/Pmsm.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Simulation/Sensors/CurrentSensor.h>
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
//   3. the plant advances by Ts with the duties held for the tick. The dq hold (VoltageHold::dq, the default) gives the dq voltages to
//      the Pmsm command, so they are held in the dq frame. The stationary hold (VoltageHold::stationary) gives the stationary voltages
//      to Pmsm::SetStationaryVoltage, so they are held in the stator frame and the dq voltage turns with the rotor within the tick, as
//      an inverter's duties do.
// The alpha-beta to dq map is the Park transform, and the phase transforms are those of the sensor block (Simulation/Sensors/CurrentSensor.h,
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
//
// Limits. The model has no clamp, so a linear scenario must not reach one. Each tick reports four limits (LimitActs): a PI output at its
// output limit, read from the controller's output after the resolve (the current PIs at 1 per unit, the speed PI at 1 per unit, the position PI
// at 5 turns per second); a PI integrator at its integrator limit, read with GetIntegral (the current PIs and the speed PI at 1 per unit; the
// position PI has no integrator); the voltage vector on the modulator's circle of radius 1/2 per unit (CurrentLoop clamps it there, and the
// loop's state holds the clamped vector); and the inverter's magnitude limit, read from the inverter's applied voltage against the command.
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
		.Add<Simulation::CurrentSensor>()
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
		.Add<Simulation::CurrentSensor>()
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
		FocCheck::Expect(false, message, __LINE__);
	}
	return FocCheck::FromDouble<T>(value);
}


// The value of a speed reference as the setter of the loop takes it: a float for an IQ loop (IQ.h: no double on an IQ run-time path), and
// the loop's own type otherwise.
template<typename T = double>
using SetterValue = std::conditional_t<IQType<T>, float, T>;


// The limits a tick can reach. A PI output at its output limit, an integrator at its integrator limit (both read from the controller), the
// voltage vector on the modulator's circle, and the inverter's magnitude limit Vdc / sqrt3 (the plant's command beyond it is scaled onto
// the limit circle).
struct LimitActs {
	bool output = false;
	bool integrator = false;
	bool radius = false;
	bool inverter = false;
};


// The ticks on which each limit acted, over a run.
struct LimitTally {
	std::size_t outputTicks = 0;
	std::size_t integratorTicks = 0;
	std::size_t radiusTicks = 0;
	std::size_t inverterTicks = 0;


	void Add(const LimitActs& acts) {
		outputTicks += acts.output ? 1 : 0;
		integratorTicks += acts.integrator ? 1 : 0;
		radiusTicks += acts.radius ? 1 : 0;
		inverterTicks += acts.inverter ? 1 : 0;
	}
};


// The radius of the modulator's linear range per unit of the bus, for SinePwm: CurrentLoop limits the voltage vector to this circle (the d
// axis first, then the q axis to the remaining radius). The duties of SinePwm stay in [0, 1] inside the circle, since each phase's deviation
// from one half is the radius times a cosine, so the circle is the limit that acts, not the duty clamp of the loop.
constexpr double modulatorRadius = 0.5;


// The output and integrator limits of the controllers, per the builders of the loops below: the current PIs (per unit of the bus), the speed
// PI (per unit of the current base) and the position PI (mechanical turns per second, no integrator).
constexpr float currentOutputLimit = 1.0f;
constexpr float currentIntegratorLimit = 1.0f;
constexpr float speedOutputLimit = 1.0f;
constexpr float speedIntegratorLimit = 1.0f;
constexpr float positionOutputLimit = 5.0f;


// A controller output or integrator at its limit. A clamp leaves the value at the limit up to the rounding of the number type (a limit such
// as 0.001 is not exact in an IQ), so a value within a relative 1e-4 of the limit, or beyond it, is taken as the clamp acting. A linear run
// keeps every output and integrator far inside.
template<typename T>
bool AtLimit(T value, float limit) {
	return std::fabs(FocCheck::ToDouble(value)) >= static_cast<double>(limit) * (1.0 - 1.0e-4);
}


// Whether an output limit of the loop acts on this tick: the current PIs' outputs (the d and q voltages per unit), the speed PI's output
// (the q reference) and the position PI's output (the speed reference), each read from its controller after the tick's resolve.
template<typename LoopType>
bool OutputLimitActs(const LoopType& loop) {
	using Config = typename LoopType::Config;
	bool acted = false;
	if constexpr (Config::template Has<Foc::Tag::CurrentLoop>) {
		using Current = typename Config::template Found<Foc::Tag::CurrentLoop>;
		const auto& current = Foc::LoopAccess::ConstDataOf<Current>(loop);
		acted = acted || AtLimit(current.idController.Get(), currentOutputLimit) || AtLimit(current.iqController.Get(), currentOutputLimit);
	}
	if constexpr (Config::template Has<Foc::Tag::SpeedLoop>) {
		using Speed = typename Config::template Found<Foc::Tag::SpeedLoop>;
		const auto& speed = Foc::LoopAccess::ConstDataOf<Speed>(loop);
		acted = acted || AtLimit(speed.controller.Get(), speedOutputLimit);
	}
	if constexpr (Config::template Has<Foc::Tag::Position>) {
		using Position = typename Config::template Found<Foc::Tag::Position>;
		const auto& position = Foc::LoopAccess::ConstDataOf<Position>(loop);
		acted = acted || AtLimit(position.controller.Get(), positionOutputLimit);
	}
	return acted;
}


// An integrator at its limit, read from the controller that has an integral term (GetIntegral). The position PI has none, so the check is
// absent for it. A clamp leaves the integrator exactly at the limit, so a value at or beyond it is taken as the clamp acting.
template<typename ControllerType>
bool IntegralAtLimit(const ControllerType& controller, float limit) {
	if constexpr (requires { controller.GetIntegral(); }) {
		return AtLimit(controller.GetIntegral(), limit);
	} else {
		return false;
	}
}


// Whether an integrator limit of the loop acts on this tick: the current PIs' integrators and the speed PI's integrator, each read after the
// tick's resolve.
template<typename LoopType>
bool IntegratorLimitActs(const LoopType& loop) {
	using Config = typename LoopType::Config;
	bool acted = false;
	if constexpr (Config::template Has<Foc::Tag::CurrentLoop>) {
		using Current = typename Config::template Found<Foc::Tag::CurrentLoop>;
		const auto& current = Foc::LoopAccess::ConstDataOf<Current>(loop);
		acted = acted || IntegralAtLimit(current.idController, currentIntegratorLimit) || IntegralAtLimit(current.iqController, currentIntegratorLimit);
	}
	if constexpr (Config::template Has<Foc::Tag::SpeedLoop>) {
		using Speed = typename Config::template Found<Foc::Tag::SpeedLoop>;
		const auto& speed = Foc::LoopAccess::ConstDataOf<Speed>(loop);
		acted = acted || IntegralAtLimit(speed.controller, speedIntegratorLimit);
	}
	return acted;
}


// Whether the voltage vector of the tick is on the modulator's circle. CurrentLoop writes the clamped (vd, vq) to the loop's state, so a clamp
// leaves the magnitude at the radius up to rounding; a magnitude within a relative 1e-4 of the radius, or beyond it, is taken as the clamp
// acting. A linear run keeps the magnitude far below the radius.
template<typename LoopType>
bool RadiusLimitActs(LoopType& loop) {
	const Foc::LoopState<typename LoopType::ValueType>& state = Foc::LoopAccess::State(loop);
	const double vd = FocCheck::ToDouble(state.vd);
	const double vq = FocCheck::ToDouble(state.vq);
	return std::sqrt(vd * vd + vq * vq) >= modulatorRadius * (1.0 - 1.0e-4);
}


// Whether the inverter limits the command of the tick, read after the plant advanced: the inverter latches the scaled voltages, so its applied
// magnitude is below the command's when the limit acted. Under the dq hold the latched voltage is the command itself. Under the stationary
// hold it is the command rotated to the plant's angle at the last stage and held in the dq frame, so its magnitude differs from the command's
// by the rounding of that rotation. The rounding is counted at 8 roundings of 2^-53 relative (the two products and the sum of each of the two
// components, and the sine and cosine at one ulp each), which is 9e-16 relative; the tolerance is 1e-12, a thousand times that. A limit that
// acts is a clamp to the inverter's circle, which is far beyond the tolerance (TestClosedHoldLimit.cpp checks both sides).
template<typename PlantType>
bool InverterLimitActs(PlantType& plant, double commandD, double commandQ) {
	const Simulation::Inverter<double>& inverter = plant.template Get<Simulation::Inverter>();
	return std::hypot(inverter.AppliedD(), inverter.AppliedQ()) < std::hypot(commandD, commandQ) * (1.0 - 1.0e-12);
}


// How the duties of the loop reach the motor. The dq hold is the command of the closed-loop tests: the dq voltage of the tick is held in the
// dq frame over the tick. The stationary hold is the inverter's: the stator-frame voltage of the duties is held over the tick, so the
// rotor turns under it within the tick (the observer's model of SensorlessSmo assumes this hold).
enum class VoltageHold : std::uint8_t {
	dq,
	stationary
};


// The phase-current sensor of the plant with an offset (A) on phases A and B and a gain error on all phases: the measured current is
// (1 + gainError) i + offset. The offsets and the gain error are the sensor's; the loop is calibrated to them by CalibrateSense.
template<typename PlantType>
void SetSenseError(PlantType& plant, double offsetA, double offsetB, double gainError) {
	Simulation::CurrentSensor<double>& sense = plant.template Get<Simulation::CurrentSensor>();
	sense.SetOffsetA(offsetA);
	sense.SetOffsetB(offsetB);
	sense.SetGainError(gainError);
}


// The calibration of a loop's CurrentSense to the sensor of SetSenseError: the offsets in per unit of CurrentBase, and the gain 1 / (1 + gain)
// on each phase, as the number type gives it (the loop's residual is the number type's rounding).
template<typename LoopType>
void CalibrateSense(LoopType& loop, double offsetA, double offsetB, double gainError) {
	using T = typename LoopType::ValueType;
	loop.SetCurrentOffset(FocCheck::FromDouble<T>(offsetA / currentBase), FocCheck::FromDouble<T>(offsetB / currentBase));
	const T gain = FocCheck::FromDouble<T>(1.0 / (1.0 + gainError));
	loop.SetCurrentGain(gain, gain);
}


// One tick of the loop on the plant: the loop reads the plant's shaft angle and phase currents, its duties become the voltage of the motor
// under the hold, and the plant advances by one tick. The loop is any FOC::Loop whose builder has AbsoluteSensor, CurrentSense and SinePwm.
// The mechanical angle is wrapped to [0, 1) turns before it is converted: an absolute sensor reads one turn, and an IQ<24, 64> holds
// +-128 turns, so an unwrapped angle would saturate after 128 turns of rotation. The return reports which limits acted on the tick.
template<VoltageHold Hold, typename PlantType, typename LoopType>
LimitActs TickSensed(PlantType& plant, LoopType& loop);


template<VoltageHold Hold = VoltageHold::dq, typename PlantType, typename LoopType>
LimitActs Tick(PlantType& plant, LoopType& loop) {
	using T = typename LoopType::ValueType;
	const Simulation::Rotor<double>& rotor = plant.template Get<Simulation::Rotor>();

	double mechanicalTurns = rotor.ThetaM() / (2.0 * pi);
	mechanicalTurns -= std::floor(mechanicalTurns);
	loop.SetMechanicalAngle(Checked<T>(mechanicalTurns, "mechanical angle (turns)"));
	return TickSensed<Hold>(plant, loop);
}


// One tick of a loop that takes no shaft angle of its own (the sensorless loop, whose angle is the observer's): the phase currents of the
// plant are read as the loop's sense takes them, the loop resolves, and its duties go to the plant under the hold (see Tick).
template<VoltageHold Hold, typename PlantType, typename LoopType>
LimitActs TickSensed(PlantType& plant, LoopType& loop) {
	using T = typename LoopType::ValueType;
	const Simulation::CurrentSensor<double>& sense = plant.template Get<Simulation::CurrentSensor>();

	loop.SetPhaseCurrents(Checked<T>(sense.PhaseA() / currentBase, "phase current A (per unit)"),
			Checked<T>(sense.PhaseB() / currentBase, "phase current B (per unit)"))
		.Resolve();

	LimitActs acts;
	acts.output = OutputLimitActs(loop);
	acts.integrator = IntegratorLimitActs(loop);
	acts.radius = RadiusLimitActs(loop);

	const typename LoopType::Out out = loop.Get();
	const double va = (FocCheck::ToDouble(out.duty[0]) - 0.5) * busVolts;
	const double vb = (FocCheck::ToDouble(out.duty[1]) - 0.5) * busVolts;
	const double theta = plant.template Get<Simulation::Pmsm>().ThetaE();
	const double alpha = va;
	const double beta = (va + 2.0 * vb) / std::sqrt(3.0);
	const double commandD = alpha * std::cos(theta) + beta * std::sin(theta);
	const double commandQ = -alpha * std::sin(theta) + beta * std::cos(theta);

	Simulation::Pmsm<double>& motor = plant.template Get<Simulation::Pmsm>();
	if constexpr (Hold == VoltageHold::stationary) {
		motor.SetStationaryVoltage(alpha, beta);
	} else {
		motor.SetVoltageCommand(commandD, commandQ);
	}
	plant.Advance(tickTime);
	acts.inverter = InverterLimitActs(plant, commandD, commandQ);
	return acts;
}


// Checks that no output, duty or inverter limit acted over a run, and prints the ticks on which each did.
inline void ExpectNoLimit(const char* name, const LimitTally& tally) {
	std::printf("%s limits: %zu ticks with a PI output at its limit, %zu with a PI integrator at its limit, %zu with the voltage vector on the "
		"modulator's circle, %zu with the inverter limiting\n", name, tally.outputTicks, tally.integratorTicks, tally.radiusTicks,
		tally.inverterTicks);
	char label[200];
	std::snprintf(label, sizeof(label), "%s: no PI output, PI integrator, modulator radius or inverter limit acts", name);
	FocCheck::Expect(tally.outputTicks == 0 && tally.integratorTicks == 0 && tally.radiusTicks == 0 && tally.inverterTicks == 0, label,
		__LINE__);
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
using CurrentPid = Pid::Controller<+[] {
	return Pid::Builder<T>()
		.Proportional(LoopCurrentProportional())
		.Integral(LoopCurrentIntegral())
		.OutputLimits(-currentOutputLimit, currentOutputLimit)
		.IntegratorLimits(-currentIntegratorLimit, currentIntegratorLimit)
		.Tracking()
		.FixedRate(20000);
}>;


template<typename T>
using SpeedPid = Pid::Controller<+[] {
	return Pid::Builder<T>()
		.Proportional(LoopSpeedProportional())
		.Integral(LoopSpeedIntegral())
		.OutputLimits(-speedOutputLimit, speedOutputLimit)
		.IntegratorLimits(-speedIntegratorLimit, speedIntegratorLimit)
		.Tracking()
		.FixedRate(500);
}>;


template<typename T>
using PositionPid = Pid::Controller<+[] {
	return Pid::Builder<T>()
		.Proportional(10.0f)
		.CyclicInput(0.0f, 1.0f)
		.OutputLimits(-positionOutputLimit, positionOutputLimit)
		.FixedRate(100);
}>;


// The loops of the scenarios. Each is a FOC loop of the number type T with the same current loop, the decoupling of the set and the sine
// PWM; the outer loop differs. The speed loop runs every 40 ticks, the position loop every 200 ticks.
template<typename T>
using SpeedLoopOf = Foc::Loop<+[] {
	return Foc::LoopBuilder<T>()
		.AbsoluteSensor(polePairs)
		.CurrentSense()
		.template CurrentLoop<CurrentPid<T>, CurrentPid<T>>()
		.Decoupling(inductance * currentBase, inductance * currentBase, flux, tickRate, busVolts)
		.template SpeedLoop<SpeedPid<T>>(speedRatio)
		.SinePwm();
}>;


template<typename T>
using PositionLoopOf = Foc::Loop<+[] {
	return Foc::LoopBuilder<T>()
		.AbsoluteSensor(polePairs)
		.CurrentSense()
		.template CurrentLoop<CurrentPid<T>, CurrentPid<T>>()
		.Decoupling(inductance * currentBase, inductance * currentBase, flux, tickRate, busVolts)
		.template Position<PositionPid<T>>(200)
		.template SpeedLoop<SpeedPid<T>>(speedRatio)
		.SinePwm();
}>;


template<typename T>
using FieldLoopOf = Foc::Loop<+[] {
	return Foc::LoopBuilder<T>()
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
