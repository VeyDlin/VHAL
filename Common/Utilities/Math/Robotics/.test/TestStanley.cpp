#include <Utilities/Math/Robotics/Path/Stanley.h>
#include <Utilities/Math/Simulation/Integrator.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>


// Host tests of the Stanley lateral controller: the steering of the cross-track term and of the heading term on a straight path, the
// direction of a sloped path, the speed term at rest, the refusals, and the closed loop of a front-axle kinematic model on a straight
// path. Angles are in turns (W4); the steering is positive to the left.
//
// The law is Snider (2009, CMU-RI-TR-09-08), section 2.3, eq. 5 (after Thrun et al. 2006, as restated there): the steering is the heading
// error term plus atan(k e / v), with the cross-track error e of the front axle. The signs are fixed here so that the steering is positive
// to the left: with psi = theta - theta_p (the vehicle's heading error) and e the path's left offset from the front axle,
// delta = atan(k e / v) - psi. The cross-track term steers toward the path (a path to the left, e > 0, steers left), and the heading term
// steers back to the path's direction. The speed term is v alone (no softening; see the wiki for the softening term, not in this version).
//
// Closed loop. The model is the front-axle kinematic bicycle at the front axle's speed v: x' = v cos(theta + delta), y' = v sin(theta + delta),
// theta' = v sin(delta) / L, with the path on the x axis. Its path offset e = -y satisfies e' = -v sin(phi) with phi = theta + delta = atan(k e / v)
// from the law, so e' = -k e / sqrt(1 + (k e / v)^2). Since |e'| <= k |e|, the continuous closed loop gives |e(t)| <= e0 exp(-k t) for
// e(0) = e0. This is exact for the continuous law, and it is the envelope the test checks.
//
// Bound of the hold (derived before the run): the steering is held over one step of dt = 0.01 s, while theta changes by at most
// dt v |delta| / L in that step. With |delta| <= k e / v + |psi| and the envelope, the phase error per step is at most dt v e0 k e^{-kt} / L
// (taking |psi| as the same order), and the error it adds to e over the run is at most sum v dt (dt v e0 k e^{-kt} / L) = v^2 dt e0 / L
// (the sum of k dt e^{-kt} is at most 1). With v = 1, dt = 0.01, e0 = 0.02, L = 2.5 that is 8e-5 m. The test bound is 2e-4 m (1 % of e0).


namespace {


using Lateral = Robotics::Stanley<+[] {
	return Robotics::StanleyBuilder<double>().Gain(1.0);
}>;


using LateralGain = Robotics::Stanley<+[] {
	return Robotics::StanleyBuilder<double>().Gain(2.0);
}>;


const std::array<Robotics::PlanePoint<double>, 3> straight = {
	Robotics::PlanePoint<double>{0.0, 0.0},
	Robotics::PlanePoint<double>{5.0, 0.0},
	Robotics::PlanePoint<double>{10.0, 0.0}};


// The front axle at (0, -0.2) is 0.2 to the right of the path, so the path lies 0.2 to its left: e = 0.2 and the steering is atan(0.2) / v
// in radians at speed v = 1, in turns after the division by 2 pi.
void CheckCrossTrack() {
	Lateral lateral;
	VHAL_CHECK(lateral.Track(straight, Robotics::PlanarPose<double>{0.0, -0.2, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(lateral.Steering(), std::atan(0.2) / (2.0 * std::numbers::pi), 1e-12);

	// The gain 2 doubles the cross-track term: atan(0.4).
	LateralGain doubled;
	VHAL_CHECK(doubled.Track(straight, Robotics::PlanarPose<double>{0.0, -0.2, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(doubled.Steering(), std::atan(0.4) / (2.0 * std::numbers::pi), 1e-12);
}


// A heading of 0.01 turn to the left of the path, at zero offset: the steering is -0.01 turn (back to the path's direction).
void CheckHeadingTerm() {
	Lateral lateral;
	VHAL_CHECK(lateral.Track(straight, Robotics::PlanarPose<double>{0.0, 0.0, 0.01}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(lateral.Steering(), -0.01, 1e-12);
}


// At rest (v = 0) the cross-track term is atan2(k e, 0) = pi/2: a quarter turn to the left for a path to the left.
void CheckSpeedAtRest() {
	Lateral lateral;
	VHAL_CHECK(lateral.Track(straight, Robotics::PlanarPose<double>{0.0, -0.2, 0.0}, 0.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(lateral.Steering(), 0.25, 1e-12);
}


// The path runs at 45 degrees (direction 1/8 turn) through the origin, the vehicle at the origin with heading 0: the offset is zero and the
// heading term is minus the heading error, -(0 - 1/8) = 1/8 turn to the left.
void CheckSlopedPath() {
	Lateral lateral;
	const std::array<Robotics::PlanePoint<double>, 2> sloped = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{1.0, 1.0}};

	VHAL_CHECK(lateral.Track(sloped, Robotics::PlanarPose<double>{0.0, 0.0, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(lateral.Steering(), 0.125, 1e-12);
}


void CheckRefusals() {
	Lateral lateral;
	VHAL_CHECK(lateral.Track(straight, Robotics::PlanarPose<double>{0.0, -0.2, 0.0}, 1.0) == ResultStatus::ok);
	const double kept = lateral.Steering();

	const std::array<Robotics::PlanePoint<double>, 1> onePoint = {Robotics::PlanePoint<double>{0.0, 0.0}};
	VHAL_CHECK(lateral.Track(onePoint, Robotics::PlanarPose<double>{0.0, -0.2, 0.0}, 1.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(lateral.Track(straight, Robotics::PlanarPose<double>{0.0, -0.2, 0.0}, -1.0) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(lateral.Steering(), kept, 0.0);

	// A gain that is not positive is refused and the previous gain is kept.
	VHAL_CHECK(lateral.SetGain(0.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(lateral.SetGain(-1.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(lateral.Track(straight, Robotics::PlanarPose<double>{0.0, -0.2, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(lateral.Steering(), kept, 0.0);
}


// The front-axle closed loop on the straight path, from e0 = 0.02 m to the left, with v = 1 m/s, k = 1, L = 2.5 m, and dt = 0.01 s.
void CheckClosedLoopEnvelope() {
	std::vector<Robotics::PlanePoint<double>> path(101);
	for (std::size_t index = 0; index < path.size(); ++index) {
		path[index] = Robotics::PlanePoint<double>{static_cast<double>(index), 0.0};
	}

	constexpr double speed = 1.0;
	constexpr double wheelbase = 2.5;
	constexpr double gain = 1.0;
	constexpr double dt = 0.01;
	constexpr double offset = 0.02;
	constexpr double twoPi = 2.0 * std::numbers::pi;

	Lateral lateral;
	std::array<double, 3> state = {0.0, -offset, 0.0};

	for (int step = 1; step <= 1000; ++step) {
		const Robotics::PlanarPose<double> pose{state[0], state[1], state[2]};
		VHAL_CHECK(lateral.Track(path, pose, speed) == ResultStatus::ok);

		const double delta = twoPi * lateral.Steering();
		auto bicycle = [speed, wheelbase, delta, twoPi](const double* current, double* derivative) {
			const double heading = twoPi * current[2];
			derivative[0] = speed * std::cos(heading + delta);
			derivative[1] = speed * std::sin(heading + delta);
			derivative[2] = speed * std::sin(delta) / (wheelbase * twoPi);
		};
		Simulation::Integrator<double, 3>::Step(state, dt, bicycle);

		const double time = step * dt;
		const double envelope = offset * std::exp(-gain * time);

		// The derived bound: 1 % of the offset.
		VHAL_CHECK(std::abs(-state[1]) <= envelope + 2e-4);
	}
}


}


int main() {
	CheckCrossTrack();
	CheckHeadingTerm();
	CheckSpeedAtRest();
	CheckSlopedPath();
	CheckRefusals();
	CheckClosedLoopEnvelope();

	return VhalCheck::Finish("TestStanley");
}
