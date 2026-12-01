#pragma once
#include <concepts>
#include <type_traits>


namespace Compensation {


// The configuration of a gravity compensation. The number type appears here once: GravityBuilder<float>() and so on. The builder
// accepts its calls in any order; the rules of the finished configuration are checked by Gravity. The units are SI: the link mass in
// kg, the distance from the joint to the centre of mass in m, and the offset torque in N m.
//
//   using Gravity = Compensation::Gravity<+[] {
//       return Compensation::GravityBuilder<float>().Link(0.5f, 0.1f).Offset(0.2f);
//   }>;
template<std::floating_point T>
class GravityBuilder {
public:
	using Real = T;


private:
	T massValue{};
	T lengthValue{};
	T offsetValue{};
	bool hasLink = false;
	bool hasOffset = false;


public:
	// One link: its mass, kg, and the distance from the joint to its centre of mass, m.
	constexpr GravityBuilder& Link(T mass, T length) {
		massValue = mass;
		lengthValue = length;
		hasLink = true;
		return *this;
	}


	// A constant torque, N m, added to the gravity torque, for a spring or a counterweight.
	constexpr GravityBuilder& Offset(T torque) {
		offsetValue = torque;
		hasOffset = true;
		return *this;
	}


	constexpr bool HasLink() const {
		return hasLink;
	}


	constexpr bool HasOffset() const {
		return hasOffset;
	}


	constexpr T MassValue() const {
		return massValue;
	}


	constexpr T LengthValue() const {
		return lengthValue;
	}


	constexpr T OffsetValue() const {
		return offsetValue;
	}
};


template<typename Builder>
concept GravityBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, GravityBuilder<typename Builder::Real>>;


}
