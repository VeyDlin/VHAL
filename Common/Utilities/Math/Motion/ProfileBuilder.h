#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <concepts>


namespace Motion {


// The limits of a motion profile. The number type appears here once. The limits are magnitudes, in units, units per second, units per
// second squared and units per second cubed. Velocity and Acceleration are required; Jerk selects the S-curve; Retarget selects the
// online trajectory, which takes a new target at any tick and needs Jerk as well. Profile.h names the class that a configuration
// selects.
//
//   using Move = Motion::Profile<+[] {
//       return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
//   }>;
template<RealType T>
class ProfileBuilder {
public:
	using Real = T;


private:
	T velocityValue{};
	T accelerationValue{};
	T jerkValue{};
	bool hasVelocity = false;
	bool hasAcceleration = false;
	bool hasJerk = false;
	bool retargets = false;


public:
	constexpr ProfileBuilder& Velocity(T limit) {
		velocityValue = limit;
		hasVelocity = true;
		return *this;
	}


	constexpr ProfileBuilder& Acceleration(T limit) {
		accelerationValue = limit;
		hasAcceleration = true;
		return *this;
	}


	constexpr ProfileBuilder& Jerk(T limit) {
		jerkValue = limit;
		hasJerk = true;
		return *this;
	}


	// The online trajectory: a target may change at any tick.
	constexpr ProfileBuilder& Retarget() {
		retargets = true;
		return *this;
	}


	constexpr bool HasVelocity() const {
		return hasVelocity;
	}


	constexpr bool HasAcceleration() const {
		return hasAcceleration;
	}


	constexpr bool HasJerk() const {
		return hasJerk;
	}


	constexpr bool Retargets() const {
		return retargets;
	}


	constexpr T VelocityLimit() const {
		return velocityValue;
	}


	constexpr T AccelerationLimit() const {
		return accelerationValue;
	}


	constexpr T JerkLimit() const {
		return jerkValue;
	}
};


template<typename Builder>
concept ProfileBuilderType = requires {
	typename Builder::Real;
} && std::same_as<Builder, ProfileBuilder<typename Builder::Real>>;


}
