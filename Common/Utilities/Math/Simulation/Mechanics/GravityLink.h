#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <cmath>
#include <concepts>
#include <cstddef>


// A single rigid link that turns about a horizontal joint under gravity, with viscous friction at the joint. The states are the
// speed and the angle of the link. The angle theta is in radians from the horizontal, the mass m is a point at the distance l from
// the joint, and g is the standard gravity. The equation is the moment of the weight about the joint (Newton's second law for
// rotation, with the gravity moment m g l cos(theta) of the point mass):
//
//   J dw/dt = Te - m g l cos(theta) - b w
//   d(theta)/dt = w
//
// Te is the drive torque of the bus (N m), J the inertia about the joint (kg m^2), b the viscous coefficient (N m s). The link has
// no other load and no stiction. The gravity moment is the same expression the gravity compensation uses, so a compensation that
// cancels it leaves the link at rest at any angle.
namespace Simulation {


template<std::floating_point T>
class GravityLink {
public:
	struct Signals {
		T speed = 0;
		T thetaM = 0;
	};


	static constexpr std::size_t states = 2;
	static constexpr int stage = 0;


private:
	T inertia = 0;
	T mass = 0;
	T length = 0;
	T viscous = 0;
	T initialSpeed = 0;
	T initialAngle = 0;
	Signals latched;


public:
	constexpr GravityLink() = default;


	// The inertia about the joint, kg m^2. It must be positive (checked by Validate).
	constexpr void SetInertia(T value) {
		inertia = value;
	}


	// The point mass at the end of the link, kg. It must be positive (checked by Validate).
	constexpr void SetMass(T value) {
		mass = value;
	}


	// The distance from the joint to the mass, m. It must be positive (checked by Validate).
	constexpr void SetLength(T value) {
		length = value;
	}


	// The viscous friction coefficient at the joint, N m s.
	constexpr void SetViscous(T value) {
		viscous = value;
	}


	constexpr void SetInitialSpeed(T value) {
		initialSpeed = value;
	}


	// The initial angle, rad from the horizontal.
	constexpr void SetInitialAngle(T value) {
		initialAngle = value;
	}


	// Checks the parameters when the chain is complete.
	constexpr void Validate() const {
		Require<"Simulation: the link inertia must be positive">(inertia > static_cast<T>(0));
		Require<"Simulation: the link mass must be positive">(mass > static_cast<T>(0));
		Require<"Simulation: the link length must be positive">(length > static_cast<T>(0));
	}


	template<typename Bus>
	constexpr void Publish(const T* state, Bus& bus) const {
		bus.speed = state[0];
		bus.thetaM = state[1];
	}


	template<typename Bus>
	constexpr void Derivative(const T* state, const Bus& bus, T* derivative) const {
		const T gravityMoment = mass * StandardGravity<T>() * length * std::cos(state[1]);

		derivative[0] = (bus.torque - gravityMoment - viscous * state[0]) / inertia;
		derivative[1] = state[0];
	}


	constexpr void Initialize(T* state) const {
		state[0] = initialSpeed;
		state[1] = initialAngle;
	}


	template<typename Bus>
	void Latch(const Bus& bus) {
		latched.speed = bus.speed;
		latched.thetaM = bus.thetaM;
	}


	// The link speed, rad/s, at the end of the last period.
	constexpr T Speed() const {
		return latched.speed;
	}


	// The link angle, rad from the horizontal, at the end of the last period (not wrapped).
	constexpr T ThetaM() const {
		return latched.thetaM;
	}
};


}
