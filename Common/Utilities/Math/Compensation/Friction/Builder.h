#pragma once
#include <concepts>
#include <cstdint>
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
	T sigma0Value{};
	T sigma1Value{};
	std::uint32_t rateValue{};
	bool hasCoulomb = false;
	bool hasViscous = false;
	bool hasBand = false;
	bool hasStribeck = false;
	bool hasLuGre = false;
	bool hasRate = false;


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


	// The LuGre bristle module: the bristle stiffness sigma0 in N m per turn, and the bristle damping sigma1 in N m s per turn. The
	// module needs the Coulomb and the Stribeck torques (the curve sets the rate), and a FixedRate (the bristle is stepped per tick).
	// The viscous term of the friction is the Viscous module (sigma2 of the sources).
	constexpr FrictionBuilder& LuGre(T stiffness, T damping) {
		sigma0Value = stiffness;
		sigma1Value = damping;
		hasLuGre = true;
		return *this;
	}


	// The tick rate of the compensation, in hertz. The LuGre bristle is stepped once per call of Compensate, by one tick.
	constexpr FrictionBuilder& FixedRate(std::uint32_t hertz) {
		rateValue = hertz;
		hasRate = true;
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


	constexpr bool HasLuGre() const {
		return hasLuGre;
	}


	constexpr bool HasFixedRate() const {
		return hasRate;
	}


	constexpr T Sigma0Value() const {
		return sigma0Value;
	}


	constexpr T Sigma1Value() const {
		return sigma1Value;
	}


	constexpr std::uint32_t FixedRateValue() const {
		return rateValue;
	}
};


template<typename Builder>
concept FrictionBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, FrictionBuilder<typename Builder::Real>>;


}
