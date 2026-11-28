#include <Utilities/Math/Motion/Profile.h>
#include <VhalCheck.h>
#include <type_traits>


// Host tests of the selection: a builder with Retarget is an OnlineTrajectory, one with a Jerk is an SCurveProfile, and one with
// neither is a TrapezoidalProfile. A selected profile is the class of its builder and moves to the target.


namespace {


using MakeBuilder = Motion::ProfileBuilder<float> (*)();

constexpr MakeBuilder trapezoidMake = +[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
};

constexpr MakeBuilder curveMake = +[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
};

constexpr MakeBuilder onlineMake = +[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f).Retarget();
};


static_assert(std::is_same_v<Motion::Profile<trapezoidMake>, Motion::TrapezoidalProfile<trapezoidMake>>);
static_assert(std::is_same_v<Motion::Profile<curveMake>, Motion::SCurveProfile<curveMake>>);
static_assert(std::is_same_v<Motion::Profile<onlineMake>, Motion::OnlineTrajectory<onlineMake>>);


void CheckSelectedMoves() {
	Motion::Profile<curveMake> curve;
	curve.Plan(0.0f, 1.0f);
	while (!curve.Done()) {
		curve.Step(0.001f);
	}
	VHAL_CHECK_NEAR(curve.Position(), 1.0, 1e-4);

	Motion::Profile<trapezoidMake> trapezoid;
	trapezoid.Plan(0.0f, 1.0f);
	while (!trapezoid.Done()) {
		trapezoid.Step(0.001f);
	}
	VHAL_CHECK_NEAR(trapezoid.Position(), 1.0, 1e-4);

	Motion::Profile<onlineMake> online;
	online.Reset(0.0f);
	online.SetTarget(1.0f);
	while (!online.Done()) {
		online.Step(0.001f);
	}
	VHAL_CHECK_NEAR(online.Position(), 1.0, 1e-4);
}


}


int main() {
	CheckSelectedMoves();

	return VhalCheck::Finish("Motion.TestProfileSelect");
}
