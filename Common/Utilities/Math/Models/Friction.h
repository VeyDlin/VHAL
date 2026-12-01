#pragma once
#include <Utilities/Math/MathUtilities.h>
#include <concepts>


// The friction torque of a rotating shaft: viscous and Coulomb, as the rotor's equation has them (Krause, Wasynczuk, Sudhoff and
// Pekarek, Analysis of Electric Machinery and Drive Systems, the mechanical equation of motion):
//
//   tau_f = b w + tc sign(w)
//
// The equation has no units of its own: b is the viscous coefficient, tc the Coulomb torque (N m) and w the speed, in the units of
// the caller. With b in N m per unit of w, the torque is in N m. The Coulomb term is zero at
// standstill, so the model has no stiction. A block that has no Coulomb friction passes zero for tc.
namespace Models {


// The viscous term, b w, in the number type of the plant. The product is floating point only: an IQ product saturates
// without a refusal, so the range of b w is not checked here.
template<std::floating_point T>
constexpr T ViscousTorque(T viscous, T speed) {
	return viscous * speed;
}


// The Coulomb term, tc sign(w), in the number type of the plant.
template<std::floating_point T>
constexpr T CoulombTorque(T coulomb, T speed) {
	return coulomb * MathUtilities::Sign(speed);
}


// The friction torque of the equation above, in the number type of the plant. A plant that subtracts the two terms in turn
// calls ViscousTorque and CoulombTorque instead, so the order of its subtractions is its own.
template<std::floating_point T>
constexpr T FrictionTorque(T viscous, T coulomb, T speed) {
	return ViscousTorque<T>(viscous, speed) + CoulombTorque<T>(coulomb, speed);
}


// The sign with a linear band of half-width band: the plain sign outside the band (|speed| at least band), and speed / band inside
// it. The two forms meet at the band's edges, so the function is continuous. A band of zero or less gives the plain sign. Used by
// the friction compensation only: the plant keeps the plain sign of CoulombTorque.
template<std::floating_point T>
constexpr T SmoothSign(T speed, T band) {
	const T magnitude = speed < static_cast<T>(0) ? -speed : speed;

	if (magnitude >= band) {
		return MathUtilities::Sign<T>(speed);
	}

	return speed / band;
}


// The static friction torque of the compensation: the viscous term and the Coulomb term with the smoothed sign of SmoothSign.
// With a band of zero it is FrictionTorque.
template<std::floating_point T>
constexpr T StaticTorque(T viscous, T coulomb, T speed, T band) {
	return ViscousTorque<T>(viscous, speed) + coulomb * SmoothSign<T>(speed, band);
}


}
