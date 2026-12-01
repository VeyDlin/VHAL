#pragma once
#include <Utilities/Math/Robotics/Path/Path.h>
#include <Utilities/Math/Robotics/Pose.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Math/Turns.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <numbers>
#include <span>


// Stanley lateral control of a path (Thrun et al. 2006, as restated in Snider 2009, CMU-RI-TR-09-08, section 2.3, eq. 5). The pose is the
// front axle's. With psi the heading error of the vehicle (theta minus the path's direction) and e the path's signed offset from the front
// axle (positive when the path lies to the left), the steering is
//
//   delta = atan(k e / v) - psi
//
// with k the gain (the builder's Gain) and v the speed in m/s. Snider's eq. 5 has the same two terms; the signs here are those of steering
// positive to the left: a path to the left steers left, and a heading to the left steers back to the path's direction. The output is the
// steering angle in turns (W4). atan(k e / v) is Atan2(k e, v), so the speed at rest is defined: a quarter turn for a path to the left.
//
// Track refuses a path that is not valid (IsPath) and a negative speed; a refusal keeps the previous steering. The search for the nearest
// point starts at the segment of the last projection (PathCursor); Reset sets it back to the first segment.
//
// Usage: the builder is the configuration, and the class is selected by the builder (Make returns the builder).
//
//   using Lateral = Robotics::Stanley<+[] {
//       return Robotics::StanleyBuilder<float>().Gain(1.0f);
//   }>;


namespace Robotics {


// The configuration of the Stanley controller. The number type is float or double. Gain is required.
template<std::floating_point T>
class StanleyBuilder {
public:
	using Real = T;


private:
	T gainValue{};
	bool hasGain = false;


public:
	// The cross-track gain k in 1/s, so that k e / v (metres times 1/s over metres per second) is dimensionless.
	constexpr StanleyBuilder& Gain(T value) {
		gainValue = value;
		hasGain = true;
		return *this;
	}


	constexpr bool HasGain() const {
		return hasGain;
	}


	constexpr T GainValue() const {
		return gainValue;
	}
};


// The Stanley controller of a configuration.
template<auto Make>
class Stanley {
public:
	using Config = decltype(Make());
	using Real = typename Config::Real;


private:
	static constexpr Config config = Make();

	static_assert(config.HasGain(), "Stanley: Gain is required");
	static_assert(config.GainValue() > Real(0), "Stanley: the gain must be positive");

	PathCursor<Real> cursor{};
	Real gain = config.GainValue();
	Real steeringValue{};


public:
	// Sets the search for the nearest point back to the first segment (a new path, or a restart).
	void Reset() {
		cursor.Reset();
	}


	// The steering of the last Track, in turns; positive to the left.
	Real Steering() const {
		return steeringValue;
	}


	// Sets the gain k. A gain that is not positive is refused and the previous gain is kept.
	ResultStatus SetGain(Real value) {
		if (!(value > Real(0))) {
			return ResultStatus::invalidParameter;
		}

		gain = value;
		return ResultStatus::ok;
	}


	// Computes the steering from the path and the front axle's pose. The speed is in m/s and is not negative.
	ResultStatus Track(std::span<const Point<Real>> path, PlanarPose<Real> pose, Real speed) {
		if (!IsPath(path) || !(speed >= Real(0))) {
			return ResultStatus::invalidParameter;
		}

		const Point<Real> front{pose.x, pose.y};
		const PathProjection<Real> projection = cursor.Project(path, front);

		const Real heading = Turns::WrapTurns(pose.theta - projection.direction);
		const Real crossTrack = Atan2(gain * projection.crossTrack, speed) / (Real(2) * std::numbers::pi_v<Real>);
		steeringValue = crossTrack - heading;
		return ResultStatus::ok;
	}
};


}
