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
// the PID test: a P position loop of 10 1/s on the load angle over the speed PI. The speed PI has the gains of the speed design of the
// PID closed-loop test: Kp = a2 wn^2 / Kt = 0.346312 V/(rad/s), Ki = Kp pm = 29.32972 V/rad (zeta 0.7, pm = 84.69 1/s).
//
// The reference of the position loop is the profile's position at each tick (20 kHz). The loop's velocity error constant is Kv = Ki / Kt
// (the speed loop's DC gain of the error) and its position loop gain is Kpos = 10 1/s.
//
// Bound on the tracking error, derived before the run. The position loop is first order in the error: e' = -Kpos e + v(t) - w_err(t),
// with v the profile velocity and w_err the speed lag of the speed loop. For a first-order loop driven by a velocity v(t), the error is
// e(t) = integral of exp(-Kpos (t - tau)) v(tau) d tau, so |e| <= v_max / Kpos. The speed loop's lag on a constant acceleration a is
// a / Kv (the speed error constant of a PI on the plant's DC gain 1 / Kt), and it adds a position error a / (Kv Kpos) = a Kt / (Ki Kpos).
// The bound is therefore v_max / Kpos + a_max Kt / (Ki Kpos) = 0.5 + 0.00571 = 0.5057 rad, for v_max = 5 rad/s and a_max = 50 rad/s^2.
// The jerk of the S-curve only shapes the transient inside that bound, so it does not appear in the bound.
//
// Bound on the final error: after the move, the error decays with the position loop's time constant 1 / Kpos = 0.1 s. The check is made
// 2.4 s after the move's end, so the residual is far below 1e-4 rad; the bound is 1e-4 rad.


namespace {


constexpr double kPeriod = 1.0 / 20000.0;
constexpr double kMotorInertia = Simulation::MaxonEc45Flat251601::RotorInertia;
constexpr double kShaftStiffness = 1000.0;
constexpr double kShaftDamping = 0.02;
constexpr double kSpeedProportional = 0.346312;
constexpr double kSpeedIntegral = 29.32972;
constexpr double kTorqueConstant = Simulation::MaxonEc45Flat251601::TorqueConstant;
constexpr double kPositionGain = 10.0;
constexpr double kVelocityLimit = 5.0;
constexpr double kAccelerationLimit = 50.0;
constexpr double kJerkLimit = 500.0;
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

// The S-curve: the jerk, acceleration and velocity limits all set. The trapezoid has no jerk limit, so its acceleration is a step.
using SCurve = Motion::Profile<+[] {
	return Motion::ProfileBuilder<double>().Velocity(kVelocityLimit).Acceleration(kAccelerationLimit).Jerk(kJerkLimit);
}>;

using Trapezoid = Motion::Profile<+[] {
	return Motion::ProfileBuilder<double>().Velocity(kVelocityLimit).Acceleration(kAccelerationLimit);
}>;


// Runs a move from 0 to kDistance with the profile as the reference of the position loop, for three seconds after the start (the move
// itself lasts about 0.6 s for both profiles). Returns the largest tracking error during the move and the final error after it.
template<typename Curve>
void CheckMove(const char* name) {
	const double trackingBound = kVelocityLimit / kPositionGain + kAccelerationLimit * kTorqueConstant / (kSpeedIntegral * kPositionGain);
	const double finalBound = 1e-4;
	const std::size_t count = 60000;

	Curve curve;
	const ResultStatus planned = curve.Plan(0.0, kDistance);
	VHAL_CHECK(planned == ResultStatus::ok);

	Shaft shaft;
	PositionCascade loop;
	loop.Level<1>().SetProportional(kSpeedProportional).SetIntegral(kSpeedIntegral);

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
	std::printf("%s: move %.4f s, largest tracking error %.6f rad (bound %.6f), final error %.3e rad\n", name, duration, largestError,
		trackingBound, finalError);

	VHAL_CHECK(curve.Done());
	VHAL_CHECK(largestError <= trackingBound);
	VHAL_CHECK(finalError <= finalBound);
	VHAL_CHECK(std::fabs(shaft.Get<Simulation::TwoMassShaft>().LoadThetaM() - kDistance) <= finalBound);
}


}


int main() {
	CheckMove<SCurve>("S-curve");
	CheckMove<Trapezoid>("trapezoid");
	return VhalCheck::Finish("ProfileClosedLoop");
}
