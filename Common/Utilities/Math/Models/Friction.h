#pragma once
#include <Utilities/Math/ConstexprMath.h>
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


// The Stribeck curve of the static model: F(v) = Fc + (Fs - Fc) exp(-|v / vs|^delta), N m, with the Coulomb torque Fc, the static
// torque Fs, the Stribeck speed vs and the exponent delta. It is the curve of Olsson (thesis, Eq. (2.7), printed p. 28) and of Canudas de
// Wit, Olsson, Astrom and Lischinsky (IEEE TAC 40(3), 1995, Eq. (4), printed p. 420), which has delta = 2.
//
// The exponent is 1 or 2 only, the two values the sources use (delta = 1 is Tustin's exponential; delta = 2 is the Gaussian). The power
// is one product or two, so the curve needs no C library function, and the exponential is ConstexprMath::Exponential, which has no
// library code. The builder refuses any other exponent before the model is reached. The accuracy of the exponential is on its wiki page.
template<std::floating_point T>
constexpr T StribeckCurve(T coulomb, T staticTorque, T stribeckSpeed, int exponent, T speed) {
	const T ratio = speed / stribeckSpeed;
	const T magnitude = ratio < static_cast<T>(0) ? -ratio : ratio;
	const T power = exponent == 1 ? magnitude : magnitude * magnitude;

	return coulomb + (staticTorque - coulomb) * ConstexprMath::Exponential<T>(-power);
}


// The static friction torque with the Stribeck curve in place of the Coulomb torque: the viscous term, and the curve times the smoothed
// sign of SmoothSign. The static model of the thesis (Eq. (3.3), printed p. 47) has this form, with sigma0 g(v) = F(v).
template<std::floating_point T>
constexpr T StribeckTorque(T viscous, T coulomb, T staticTorque, T stribeckSpeed, int exponent, T speed, T band) {
	return ViscousTorque<T>(viscous, speed) + StribeckCurve<T>(coulomb, staticTorque, stribeckSpeed, exponent, speed) * SmoothSign<T>(speed, band);
}


// The LuGre rate a = sigma0 |v| / F(v), in 1/s, with F the Stribeck curve of StribeckCurve. It is the coefficient of the bristle
// equation dz/dt = v - a z of Canudas de Wit, Olsson, Astrom and Lischinsky (IEEE TAC 40(3), 1995, Eq. (1)), where g(v) = F(v) / sigma0
// and a = |v| / g(v). The curve is at least the Coulomb torque, so the division needs a Coulomb torque above zero, which the builder
// requires. The thesis (Olsson 1996, Eq. (3.1), printed p. 46) gives the same equation.
template<std::floating_point T>
constexpr T LuGreRate(T sigma0, T coulomb, T staticTorque, T stribeckSpeed, int exponent, T speed) {
	const T magnitude = speed < static_cast<T>(0) ? -speed : speed;

	return sigma0 * magnitude / StribeckCurve<T>(coulomb, staticTorque, stribeckSpeed, exponent, speed);
}


// The bristle after seconds with the speed held over the step: the exact solution of dz/dt = v - a z with a and v constant,
//
//   z(t + h) = z e^(-a h) + v h (1 - e^(-a h)) / (a h),
//
// which is the equilibrium v / a plus the decay of the start from it. Its factor (1 - e^(-x)) / x is ConstexprMath::Expm1 over -x, and
// it is 1 at x = 0. The step is stable for every a > 0, so a stiff bristle (a h far above one) does not diverge. The exponential is
// ConstexprMath::Exponential, which uses no library code.
template<std::floating_point T>
constexpr T LuGreBristleStep(T rate, T speed, T bristle, T seconds) {
	const T x = rate * seconds;
	const T decay = ConstexprMath::Exponential<T>(-x);
	const T factor = x > static_cast<T>(0) ? -ConstexprMath::Expm1<T>(-x) / x : static_cast<T>(1);

	return bristle * decay + speed * seconds * factor;
}


}
