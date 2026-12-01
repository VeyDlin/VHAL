#include <Utilities/Math/Motion/Profile.h>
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
#include <cmath>
#include <cstddef>
#include <cstdio>


// Closed-loop host tests of a motion profile feeding the position loop. The plant is the two-mass shaft of the maxon set (the brushed-
// equivalent terminal values, a motor and a load of J = 1.35e-5 kg m^2 joined by a 1000 N m/rad spring), and the loop is the cascade of
// the PID closed-loop test: a P position loop of Kpos = 10 1/s on the load angle over the speed PI with Kp = 0.346312 V/(rad/s) and
// Ki = 29.32972 V/rad (zeta 0.7, pm = 84.69 1/s, the speed design of the PID closed-loop test).
//
// The reference of the position loop is the profile's position at each tick (20 kHz).
//
// Bound on the tracking error, derived before the runs. The position loop is first order in the error, e' = -Kpos e + v(t) - s(t), where
// v is the profile velocity and s the speed error of the speed loop. Two terms:
//   - the velocity term: for a first-order loop driven by v(t), e(t) = integral of exp(-Kpos (t - tau)) v(tau) d tau, so |e| <= v_max / Kpos;
//   - the speed-lag term: the speed loop is a PI on the plant's DC gain 1 / Kt, with velocity error constant Kv = Ki / Kt. A speed error that
//     follows the acceleration is a / Kv (quasi-static), and it moves the position by a / (Kv Kpos) = a Kt / (Ki Kpos). The jerk j moves the
//     speed error by j / (Kv w_s) in the transient, where w_s = 98 rad/s is the slowest real pole of the speed loop on the two-mass plant
//     (the cubic of J_total = 2 J with the design gains has its roots at -98.7, -358 and -1343 1/s). So the bound is
//         v_max / Kpos + (a_max + j_max / w_s) Kt / (Ki Kpos).
//     For v_max = 5, a_max = 50 and j_max = 500 this is 0.5 + 0.0063 = 0.5063 rad; for the trapezoid (no jerk) it is 0.5057 rad.
//     For the low-speed case (v_max = 0.02, a_max = 50, j_max = 500) the terms are 0.0020 and 0.0063, so the acceleration term dominates.
//
// Bound on the final error: after the move the error decays with the time constant 1 / Kpos = 0.1 s, and the check is made 2.4 s after the
// move's end, so the residual is far below 1e-4 rad; the bound is 1e-4 rad.
//
// Durations (for the run lengths): the S-curve of v = 5, a = 50, j = 500 over 2 rad lasts 0.6 s; the trapezoid of the same v and a lasts
// 0.5 s (0.1 s accelerate, 0.3 s cruise, 0.1 s decelerate); the low-speed moves of 0.1 rad at 0.02 rad/s last about 5 s.


namespace {


constexpr double kPeriod = 1.0 / 20000.0;
constexpr double kMotorInertia = Simulation::MaxonEc45Flat251601::RotorInertia;
constexpr double kShaftStiffness = 1000.0;
constexpr double kShaftDamping = 0.02;
constexpr double kSpeedProportional = 0.346312;
constexpr double kSpeedIntegral = 29.32972;
constexpr double kSpeedLoopSlowestPole = 98.0;
constexpr double kTorqueConstant = Simulation::MaxonEc45Flat251601::TorqueConstant;
constexpr double kPositionGain = 10.0;
constexpr double kVelocityLimit = 5.0;
constexpr double kAccelerationLimit = 50.0;
constexpr double kJerkLimit = 500.0;
constexpr double kLowVelocityLimit = 0.02;
constexpr double kLowDistance = 0.1;
constexpr double kDistance = 2.0;
constexpr double kPi = 3.141592653589793;


constexpr Simulation::BrushedDc<double>::Parameters kMotor{
	Simulation::MaxonEc45Flat251601::TerminalResistance,
	Simulation::MaxonEc45Flat251601::TerminalInductance,
	kTorqueConstant
};


using Shaft = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::BrushedDc>(kMotor)
		.Add<Simulation::TwoMassShaft>()
		.MotorInertia(kMotorInertia)
		.LoadInertia(kMotorInertia)
		.Stiffness(kShaftStiffness)
		.Damping(kShaftDamping)
		.Substeps(4);
}>;

using SpeedPi = PID::Controller<+[] {
	return PID::Builder<double>().Proportional(1.0).Integral(1.0).OutputLimits(-24.0, 24.0).FixedRate(20000);
}>;

using Position = PID::Controller<+[] {
	return PID::Builder<double>()
		.Proportional(kPositionGain)
		.CyclicInput(-kPi, kPi)
		.OutputLimits(-200.0, 200.0)
		.FixedRate(2000);
}>;

using PositionCascade = PID::Cascade<Position, SpeedPi, 10>;

// The profiles. The S-curves have the jerk limit; the trapezoids have none, so their acceleration is a step.
using SCurve = Motion::Profile<+[] {
	return Motion::ProfileBuilder<double>().Velocity(kVelocityLimit).Acceleration(kAccelerationLimit).Jerk(kJerkLimit);
}>;

using Trapezoid = Motion::Profile<+[] {
	return Motion::ProfileBuilder<double>().Velocity(kVelocityLimit).Acceleration(kAccelerationLimit);
}>;

using LowSpeedSCurve = Motion::Profile<+[] {
	return Motion::ProfileBuilder<double>().Velocity(kLowVelocityLimit).Acceleration(kAccelerationLimit).Jerk(kJerkLimit);
}>;

using LowSpeedTrapezoid = Motion::Profile<+[] {
	return Motion::ProfileBuilder<double>().Velocity(kLowVelocityLimit).Acceleration(kAccelerationLimit);
}>;


// Runs a move from 0 with the profile as the reference of the position loop, for the given number of ticks (the move plus a settling
// time). Checks the largest tracking error during the move against the bound of the header, and the final error after it.
template<typename Curve>
void CheckMove(const char* name, double velocity, double acceleration, double jerk, double distance, std::size_t count) {
	const double jerkTerm = jerk / kSpeedLoopSlowestPole;
	const double trackingBound = velocity / kPositionGain + (acceleration + jerkTerm) * kTorqueConstant / (kSpeedIntegral * kPositionGain);
	const double finalBound = 1e-4;

	Curve curve;
	const ResultStatus planned = curve.Plan(0.0, distance);
	VHAL_CHECK(planned == ResultStatus::ok);

	Shaft shaft;
	PositionCascade loop;
	VHAL_CHECK(loop.Level<1>().SetProportional(kSpeedProportional) == ResultStatus::ok);
	VHAL_CHECK(loop.Level<1>().SetIntegral(kSpeedIntegral) == ResultStatus::ok);

	double largestError = 0.0;
	const double duration = curve.Duration();
	for (std::size_t index = 0; index < count; ++index) {
		const double reference = curve.Position();
		const double angle = shaft.Get<Simulation::TwoMassShaft>().LoadThetaM();
		if (!curve.Done()) {
			largestError = std::max(largestError, std::fabs(reference - angle));
		}

		loop.SetReference(reference);
		loop.Level<0>().SetFeedback(angle);
		loop.Level<1>().SetFeedback(shaft.Get<Simulation::TwoMassShaft>().Speed());
		loop.Resolve();
		shaft.Get<Simulation::BrushedDc>().SetVoltageCommand(loop.Get());
		shaft.Advance(kPeriod);
		curve.Step(kPeriod);
	}

	const double finalError = std::fabs(curve.Position() - shaft.Get<Simulation::TwoMassShaft>().LoadThetaM());
	std::printf("%s: move %.4f s, largest tracking error %.6f rad (bound %.6f, velocity %.6f, acceleration %.6f, jerk %.6f), final %.3e rad\n",
		name, duration, largestError, trackingBound, velocity / kPositionGain,
		acceleration * kTorqueConstant / (kSpeedIntegral * kPositionGain), jerkTerm * kTorqueConstant / (kSpeedIntegral * kPositionGain),
		finalError);

	VHAL_CHECK(curve.Done());
	VHAL_CHECK(largestError <= trackingBound);
	VHAL_CHECK(finalError <= finalBound);
	VHAL_CHECK(std::fabs(shaft.Get<Simulation::TwoMassShaft>().LoadThetaM() - distance) <= finalBound);
}


}


int main() {
	CheckMove<SCurve>("S-curve", kVelocityLimit, kAccelerationLimit, kJerkLimit, kDistance, 60000);
	CheckMove<Trapezoid>("trapezoid", kVelocityLimit, kAccelerationLimit, 0.0, kDistance, 60000);
	CheckMove<LowSpeedSCurve>("low-speed S-curve", kLowVelocityLimit, kAccelerationLimit, kJerkLimit, kLowDistance, 180000);
	CheckMove<LowSpeedTrapezoid>("low-speed trapezoid", kLowVelocityLimit, kAccelerationLimit, 0.0, kLowDistance, 180000);
	return VhalCheck::Finish("ProfileClosedLoop");
}
