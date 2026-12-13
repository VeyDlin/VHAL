#include <Utilities/Math/Robotics/Path/PurePursuit.h>
#include <Utilities/Math/Simulation/Integrator.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>


// Host tests of the pure pursuit: the curvature of the lookahead arc on a straight path, its heading and wheelbase forms, the
// adaptive lookahead with its limits, the end of the path, the refusals, the forward-only cursor, and the closed loops of a kinematic
// bicycle on a straight path and on a circle. Angles are in turns (W4); the internal radians are 2 pi times a turn.
//
// The law is Snider (2009), CMU-RI-TR-09-08, section 2.2: kappa = 2 sin(alpha) / Ld (eq. 2), delta = atan(kappa L) (eq. 3), and
// with e the lateral offset of the lookahead point, kappa = 2 e / Ld^2 (eq. 4). Here e is the offset of the lookahead point in the
// vehicle frame, positive to the left, and the steering is positive to the left. The lookahead distance is Ld = clamp(k v, min, max)
// (Snider section 2.2.1, with k, min and max as the builder's gain and limits).
//
// Straight path, the vehicle at (0, y0) with heading 0 and the path on the x axis: the lookahead point (sqrt(Ld^2 - y0^2), 0) has the
// lateral offset -y0 in the vehicle frame, so kappa = -2 y0 / Ld^2 exactly. With the heading theta = 1/4 turn (pi/2) and the vehicle at
// the origin, the point (Ld, 0) has the lateral offset -Ld, so kappa = -2 / Ld.
//
// The closed loop: the kinematic bicycle of the rear axle, x' = v cos psi, y' = v sin psi, psi' = v tan(delta) / L, with the path on
// the x axis and psi = 2 pi theta. The linearisation e' = v psi, psi' = -(2 v / Ld^2)(e + Ld psi) has the characteristic
// s^2 + (2v / Ld) s + 2 v^2 / Ld^2: omega_n = sqrt(2) v / Ld, zeta = 1 / sqrt(2). With psi(0) = 0 and e(0) = e0 the solution is
// e(t) = e0 exp(-v t / Ld) (cos(v t / Ld) + sin(v t / Ld)), since zeta omega_n = v / Ld and omega_d = v / Ld. Its envelope is
// |e(t)| <= sqrt(2) e0 exp(-v t / Ld).
//
// Bound of the closed loop (derived before the run): the nonlinear terms are sin psi - psi, tan delta - delta and the
// sqrt(Ld^2 - y^2) of the lookahead point. Their relative sizes are of order (e0 / Ld)^2 = (0.02 / 2)^2 = 1e-4 and of order delta^2 / 3
// with |delta| <= L kappa <= 2.5 * 2 * 0.02 / 4 = 0.025 (so 2e-4). The zero-order hold of the steering over one step of dt = 0.01 s
// changes the steering by at most dt times its rate, which is of order 0.025 * omega_n = 0.02 per second, so the hold error per step is
// of order 2e-4 * dt. Summed over the run these stay below 1e-5 m, so the test bound is 1 % of e0, 2e-4 m.
//
// The closed loop is checked at every step against e(t) to 2e-4, and the envelope to the same bound.


namespace {


using Fixed = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<double>().Lookahead(0.5);
}>;


using Far = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<double>().Lookahead(2.0);
}>;


using Wheeled = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<double>().Lookahead(1.0).Wheelbase(2.5);
}>;


using FarWheeled = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<double>().Lookahead(2.0).Wheelbase(2.5);
}>;


using Adaptive = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<double>().AdaptiveLookahead(0.8, 0.3, 2.0);
}>;


const std::array<Robotics::PlanePoint<double>, 3> straight = {
	Robotics::PlanePoint<double>{0.0, 0.0},
	Robotics::PlanePoint<double>{5.0, 0.0},
	Robotics::PlanePoint<double>{10.0, 0.0}};


// The lookahead curvature on a straight path needs no steering limits: the closed form is exact to rounding.
void CheckStraightOffset() {
	Fixed follow;

	// Vehicle at (0, 0.2): kappa = -2 * 0.2 / 0.5^2 = -1.6 (the path is to the right, so the steering is to the right).
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.2, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), -1.6, 1e-12);
}


void CheckHeadingLeft() {
	Fixed follow;

	// Heading pi/2 (0.25 turn) at the origin: the lookahead point (0.5, 0) is 0.5 to the right of the vehicle, so
	// kappa = 2 * (-0.5) / 0.25 = -4 = -2 / Ld.
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.0, 0.25}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), -4.0, 1e-12);
}


void CheckWheelbase() {
	Wheeled follow;

	// kappa = -2 * 0.1 / 1^2 = -0.2 and the steering angle atan(L kappa) = atan(-0.5) in radians, in turns after the division by 2 pi.
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.1, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), std::atan(-0.5) / (2.0 * std::numbers::pi), 1e-12);
}


void CheckAdaptiveLookahead() {
	Adaptive follow;

	// Ld = clamp(0.8 v, 0.3, 2.0). With the vehicle at (0, 0.1): kappa = -0.2 / Ld^2 for each speed.
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.1, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), -0.2 / (0.8 * 0.8), 1e-12);

	// 0.8 * 0.1 = 0.08 is below the minimum 0.3.
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.1, 0.0}, 0.1) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), -0.2 / (0.3 * 0.3), 1e-12);

	// 0.8 * 5 = 4 is above the maximum 2.0.
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.1, 0.0}, 5.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), -0.2 / (2.0 * 2.0), 1e-12);
}


void CheckEndOfPath() {
	Far follow;
	const std::array<Robotics::PlanePoint<double>, 2> shortPath = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{1.0, 0.0}};

	// The path ends at distance 1.02 from (0, 0.2), inside Ld = 2: the last point is the target, the status says so, and the
	// steering is kappa = 2 * (-0.2) / 2^2 = -0.1 toward it.
	VHAL_CHECK(follow.Track(shortPath, Robotics::PlanarPose<double>{0.0, 0.2, 0.0}, 1.0) == ResultStatus::outOfRange);
	VHAL_CHECK_NEAR(follow.Steering(), -0.1, 1e-12);
}


void CheckRefusals() {
	Fixed follow;
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.2, 0.0}, 1.0) == ResultStatus::ok);
	const double kept = follow.Steering();

	const std::array<Robotics::PlanePoint<double>, 1> onePoint = {Robotics::PlanePoint<double>{0.0, 0.0}};
	const std::array<Robotics::PlanePoint<double>, 3> repeated = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{5.0, 0.0}};

	VHAL_CHECK(follow.Track(onePoint, Robotics::PlanarPose<double>{0.0, 0.2, 0.0}, 1.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(follow.Track(repeated, Robotics::PlanarPose<double>{0.0, 0.2, 0.0}, 1.0) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(follow.Steering(), kept, 0.0);

	// A lookahead that is not positive is refused and the previous one is kept (the value 0.5 still gives -1.6).
	VHAL_CHECK(follow.SetLookahead(0.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(follow.SetLookahead(-1.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(follow.Track(straight, Robotics::PlanarPose<double>{0.0, 0.2, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), -1.6, 1e-12);

	// A negative speed is refused by the adaptive lookahead only.
	Adaptive adaptive;
	VHAL_CHECK(adaptive.Track(straight, Robotics::PlanarPose<double>{0.0, 0.1, 0.0}, -1.0) == ResultStatus::invalidParameter);
}


// The cursor searches the segments from the last one projected forward. The path doubles back: after the vehicle is projected on
// the last segment (the one at y = 1), a position near the first segment is not projected there, and Reset restores the search.
void CheckForwardCursor() {
	Fixed follow;
	const std::array<Robotics::PlanePoint<double>, 4> doubleBack = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{10.0, 0.0},
		Robotics::PlanePoint<double>{10.0, 1.0},
		Robotics::PlanePoint<double>{0.0, 1.0}};

	VHAL_CHECK(follow.Track(doubleBack, Robotics::PlanarPose<double>{5.0, 0.9, 0.0}, 1.0) == ResultStatus::ok);

	// The cursor is on the segment at y = 1. The circle of radius 0.5 around (5, 0.05) does not reach it (its distance is 0.95),
	// so the end of the path (0, 1) is the target: kappa = 2 * 0.95 / 0.5^2 = 7.6.
	VHAL_CHECK(follow.Track(doubleBack, Robotics::PlanarPose<double>{5.0, 0.05, 0.0}, 1.0) == ResultStatus::outOfRange);
	VHAL_CHECK_NEAR(follow.Steering(), 7.6, 1e-12);

	// After Reset the search starts at the first segment: the lookahead point (5 + sqrt(0.25 - 0.0025), 0) gives
	// kappa = 2 * (-0.05) / 0.25 = -0.4.
	follow.Reset();
	VHAL_CHECK(follow.Track(doubleBack, Robotics::PlanarPose<double>{5.0, 0.05, 0.0}, 1.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(follow.Steering(), -0.4, 1e-12);
}


// The closed loop of the kinematic bicycle on the straight path, with the rear-axle steering from the wheelbase form.
void CheckClosedLoopEnvelope() {
	std::array<Robotics::PlanePoint<double>, 101> path{};
	for (std::size_t index = 0; index < path.size(); ++index) {
		path[index] = Robotics::PlanePoint<double>{static_cast<double>(index), 0.0};
	}

	constexpr double speed = 1.0;
	constexpr double wheelbase = 2.5;
	constexpr double lookahead = 2.0;
	constexpr double dt = 0.01;
	constexpr double offset = 0.02;
	constexpr double twoPi = 2.0 * std::numbers::pi;

	FarWheeled follow;
	std::array<double, 3> state = {0.0, offset, 0.0};

	for (int step = 1; step <= 1000; ++step) {
		const Robotics::PlanarPose<double> pose{state[0], state[1], state[2]};
		VHAL_CHECK(follow.Track(path, pose, speed) == ResultStatus::ok);

		// The steering is held over the step (zero-order hold); its angle in radians is 2 pi times the output in turns.
		const double delta = twoPi * follow.Steering();
		auto bicycle = [speed, wheelbase, delta, twoPi](const double* current, double* derivative) {
			const double psi = twoPi * current[2];
			derivative[0] = speed * std::cos(psi);
			derivative[1] = speed * std::sin(psi);
			derivative[2] = speed * std::tan(delta) / (wheelbase * twoPi);
		};
		Simulation::Integrator<double, 3>::Step(state, dt, bicycle);

		const double time = step * dt;
		const double decay = offset * std::exp(-speed * time / lookahead);
		const double linear = decay * (std::cos(speed * time / lookahead) + std::sin(speed * time / lookahead));

		// The derived bound: 1 % of the offset.
		VHAL_CHECK(std::abs(state[1] - linear) <= 2e-4);
		VHAL_CHECK(std::abs(state[1]) <= std::sqrt(2.0) * decay + 2e-4);
	}
}


// The circle of radius R about the origin, traversed counter-clockwise from (R, 0) with the heading tangent (1/4 turn). Its lookahead
// point at distance Ld from the rear axle at (R, 0), at the angle phi of the path, has the lateral offset R (1 - cos phi) and the
// squared distance Ld^2 = 2 R^2 (1 - cos phi), so kappa = 2 y_L / Ld^2 = 1/R for every phi. The circle is therefore a solution of the
// closed loop, and the steady cross-track error of pure pursuit on it is zero for the kinematic model. The path is a polyline of N = 1000
// points; its chords lie inside the circle by at most the sagitta s^2 / (8 R) with s = 2 pi R / N = 0.0314 m, that is 2.5e-5 m. The test
// bound is 1e-4 m, four sagittas: the lookahead point on a chord adds no more than the sagitta. The RK4 error on the circle is below
// 1e-9 m over the run (the step is 0.01 s at omega = v / R = 0.2 rad/s), so it does not set the bound.
void CheckCircleInvariant() {
	constexpr double radius = 5.0;
	constexpr double speed = 1.0;
	constexpr double wheelbase = 2.5;
	constexpr double dt = 0.01;
	constexpr double twoPi = 2.0 * std::numbers::pi;
	constexpr std::size_t vertices = 1000;

	std::vector<Robotics::PlanePoint<double>> circle(vertices + 1);
	for (std::size_t index = 0; index <= vertices; ++index) {
		const double angle = twoPi * static_cast<double>(index) / static_cast<double>(vertices);
		circle[index] = Robotics::PlanePoint<double>{radius * std::cos(angle), radius * std::sin(angle)};
	}

	FarWheeled follow;
	std::array<double, 3> state = {radius, 0.0, 0.25};

	for (int step = 1; step <= 2000; ++step) {
		const Robotics::PlanarPose<double> pose{state[0], state[1], state[2]};
		VHAL_CHECK(follow.Track(circle, pose, speed) == ResultStatus::ok);

		const double delta = twoPi * follow.Steering();
		auto bicycle = [speed, wheelbase, delta, twoPi](const double* current, double* derivative) {
			const double psi = twoPi * current[2];
			derivative[0] = speed * std::cos(psi);
			derivative[1] = speed * std::sin(psi);
			derivative[2] = speed * std::tan(delta) / (wheelbase * twoPi);
		};
		Simulation::Integrator<double, 3>::Step(state, dt, bicycle);

		const double radial = std::sqrt(state[0] * state[0] + state[1] * state[1]);
		VHAL_CHECK(std::abs(radial - radius) <= 1e-4);
	}
}


}


int main() {
	CheckCircleInvariant();
	CheckStraightOffset();
	CheckHeadingLeft();
	CheckWheelbase();
	CheckAdaptiveLookahead();
	CheckEndOfPath();
	CheckRefusals();
	CheckForwardCursor();
	CheckClosedLoopEnvelope();

	return VhalCheck::Finish("TestPurePursuit");
}
