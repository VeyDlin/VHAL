#pragma once
#include <Utilities/Math/Trig.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <numbers>


// Odometry of a differential drive: the pose of a two-wheeled vehicle from the wheel speeds. The units are metres and seconds, and
// the angles are in turns (W4): the heading is in turns and the wheel speeds are in turns per second. A turn is 2 pi radians.
//
// The equations come from the unicycle kinematics of the body, x' = v cos(theta), y' = v sin(theta), theta' = omega, with the body
// speed v = r (wR + wL) / 2 and the turn rate omega = r (wR - wL) / b, where r is the wheel radius and b the track. The wheel speeds
// are converted to radians per second (2 pi per turn) before the rate is formed. Both integrations are derived in the wiki
// (DifferentialDrive.md). With phi = omega dt / 2 and the mid-step heading theta + phi:
//   - Midpoint: the step is v dt cos(theta + phi) and v dt sin(theta + phi), the heading advances by omega dt. The error of this step
//     is the factor 1 - sin(phi) / phi of the exact step, so the midpoint form is the first-order approximation of the arc.
//   - ExactArc: the same step with the factor sin(phi) / phi, which is exact for a constant speed and a constant turn rate.
// Both forms have no division by omega. A step of zero turn rate has phi = 0 and the factor is 1.
//
// The heading is not wrapped: it grows with the turning, and the caller wraps it with Turns::WrapTurns when it needs the interval
// [-1/2, 1/2].
//
// Usage: the builder selects the integration, and the class is selected by the builder (Make returns the builder).
//
//   using Odometry = Robotics::DifferentialDrive<+[] {
//       return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Track(0.30).ExactArc();
//   }>;


namespace Robotics {


// A planar pose: the position of the body in the plane (metres) and its heading (turns).
template<std::floating_point T>
struct PlanarPose {
	T x{};
	T y{};
	T theta{};
};


// The configuration of the differential drive. The number type is float or double. WheelRadius and Track are required, and one of
// Midpoint and ExactArc is required. Only the chosen integration is instantiated.
template<std::floating_point T>
class DifferentialDriveBuilder {
public:
	using Real = T;


private:
	T radiusValue{};
	T trackValue{};
	bool hasRadius = false;
	bool hasTrack = false;
	bool midpointSelected = false;
	bool exactArcSelected = false;


public:
	constexpr DifferentialDriveBuilder& WheelRadius(T radius) {
		radiusValue = radius;
		hasRadius = true;
		return *this;
	}


	// The distance between the two wheels, in metres.
	constexpr DifferentialDriveBuilder& Track(T width) {
		trackValue = width;
		hasTrack = true;
		return *this;
	}


	constexpr DifferentialDriveBuilder& Midpoint() {
		midpointSelected = true;
		return *this;
	}


	constexpr DifferentialDriveBuilder& ExactArc() {
		exactArcSelected = true;
		return *this;
	}


	constexpr bool HasWheelRadius() const {
		return hasRadius;
	}


	constexpr bool HasTrack() const {
		return hasTrack;
	}


	constexpr bool UsesMidpoint() const {
		return midpointSelected;
	}


	constexpr bool UsesExactArc() const {
		return exactArcSelected;
	}


	constexpr T RadiusValue() const {
		return radiusValue;
	}


	constexpr T TrackValue() const {
		return trackValue;
	}
};


// The odometry of a configuration. The pose starts at the origin, or at the pose given to Reset.
template<auto Make>
class DifferentialDrive {
public:
	using Config = decltype(Make());
	using Real = typename Config::Real;


private:
	static constexpr Config config = Make();
	static constexpr bool exactArc = config.UsesExactArc();

	static_assert(config.HasWheelRadius(), "DifferentialDrive: WheelRadius is required");
	static_assert(config.HasTrack(), "DifferentialDrive: Track is required");
	static_assert(config.RadiusValue() > Real(0), "DifferentialDrive: the wheel radius must be positive");
	static_assert(config.TrackValue() > Real(0), "DifferentialDrive: the track must be positive");
	static_assert(config.UsesMidpoint() != config.UsesExactArc(), "DifferentialDrive: one of Midpoint and ExactArc is required");

	PlanarPose<Real> pose{};


public:
	void Reset(PlanarPose<Real> start) {
		pose = start;
	}


	PlanarPose<Real> Pose() const {
		return pose;
	}


	// Advances the pose by dt seconds at the given wheel speeds (turns per second). A dt that is not positive is refused, and the pose
	// is kept.
	ResultStatus Update(Real leftTurnsPerSecond, Real rightTurnsPerSecond, Real dt) {
		if (!(dt > Real(0))) {
			return ResultStatus::invalidParameter;
		}

		constexpr Real wheelRadius = config.RadiusValue();
		constexpr Real track = config.TrackValue();
		constexpr Real radiansPerTurn = Real(2) * std::numbers::pi_v<Real>;

		const Real leftRadPerSecond = leftTurnsPerSecond * radiansPerTurn;
		const Real rightRadPerSecond = rightTurnsPerSecond * radiansPerTurn;
		const Real speed = wheelRadius * (rightRadPerSecond + leftRadPerSecond) / Real(2);
		const Real turnRate = wheelRadius * (rightRadPerSecond - leftRadPerSecond) / track;
		const Real turn = turnRate * dt;
		const Real half = turn / Real(2);
		const Real heading = pose.theta * radiansPerTurn + half;

		Real scale = Real(1);
		if constexpr (exactArc) {
			if (half != Real(0)) {
				scale = Sin(half) / half;
			}
		}

		const Real distance = speed * dt * scale;
		pose.x += distance * Cos(heading);
		pose.y += distance * Sin(heading);
		pose.theta += turn / radiansPerTurn;
		return ResultStatus::ok;
	}
};


}
