#pragma once
#include <concepts>
#include <type_traits>


namespace Compensation {


// The configuration of a friction compensation. The number type appears here once: FrictionBuilder<float>() and so on. The builder
// accepts its calls in any order; the rules of the finished configuration are checked by Friction. The coefficients are in the units
// of the loop, which the compensation does not convert: the Coulomb torque in N m, the viscous coefficient in N m per turn/s, and the
// band half-width in turns/s.
//
//   using Friction = Compensation::Friction<+[] {
//       return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Viscous(0.002f).Band(0.001f);
//   }>;
template<std::floating_point T>
class FrictionBuilder {
public:
	using Real = T;


private:
	T coulombValue{};
	T viscousValue{};
	T bandValue{};
	T staticValue{};
	T stribeckSpeedValue{};
	int exponentValue{};
	bool hasCoulomb = false;
	bool hasViscous = false;
	bool hasBand = false;
	bool hasStribeck = false;


public:
	// The Coulomb torque, N m: the sign term of the friction.
	constexpr FrictionBuilder& Coulomb(T torque) {
		coulombValue = torque;
		hasCoulomb = true;
		return *this;
	}


	// The viscous coefficient, N m per turn/s: the term that is proportional to the speed.
	constexpr FrictionBuilder& Viscous(T coefficient) {
		viscousValue = coefficient;
		hasViscous = true;
		return *this;
	}


	// The half-width of the linear band around zero speed, turns/s. Inside the band the sign term is speed / width.
	constexpr FrictionBuilder& Band(T width) {
		bandValue = width;
		hasBand = true;
		return *this;
	}


	// The Stribeck curve: the static torque Fs at zero speed, N m (at least the Coulomb torque), the Stribeck speed vs in turns/s, and
	// the exponent delta of the curve, which is 1 (Tustin's exponential) or 2 (the Gaussian form, TAC95 Eq. (4)). Any other value is refused.
	constexpr FrictionBuilder& Stribeck(T staticTorque, T stribeckSpeed, int exponent) {
		staticValue = staticTorque;
		stribeckSpeedValue = stribeckSpeed;
		exponentValue = exponent;
		hasStribeck = true;
		return *this;
	}


	constexpr bool HasCoulomb() const {
		return hasCoulomb;
	}


	constexpr bool HasViscous() const {
		return hasViscous;
	}


	constexpr bool HasBand() const {
		return hasBand;
	}


	constexpr T CoulombValue() const {
		return coulombValue;
	}


	constexpr T ViscousValue() const {
		return viscousValue;
	}


	constexpr T BandValue() const {
		return bandValue;
	}


	constexpr bool HasStribeck() const {
		return hasStribeck;
	}


	constexpr T StaticValue() const {
		return staticValue;
	}


	constexpr T StribeckSpeedValue() const {
		return stribeckSpeedValue;
	}


	constexpr int ExponentValue() const {
		return exponentValue;
	}
};


template<typename Builder>
concept FrictionBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, FrictionBuilder<typename Builder::Real>>;


}
