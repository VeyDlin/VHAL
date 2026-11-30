#pragma once
#include <Utilities/Math/MathUtilities.h>
#include <concepts>


// The friction torque of a rotating shaft: viscous and Coulomb, as the rotor's equation has them (Krause, Wasynczuk, Sudhoff and
// Pekarek, Analysis of Electric Machinery and Drive Systems, the mechanical equation of motion):
//
//   tau_f = b w + tc sign(w)
//
// b is the viscous coefficient (N m s/rad), tc the Coulomb torque (N m) and w the speed (rad/s). The Coulomb term is zero at
// standstill, so the model has no stiction. A block that has no Coulomb friction passes zero for tc.
namespace Models {


// The friction torque of the equation above, in the number type of the plant.
template<std::floating_point T>
constexpr T FrictionTorque(T viscous, T coulomb, T speed) {
	return viscous * speed + coulomb * MathUtilities::Sign(speed);
}


}
