#pragma once
#include <concepts>


namespace Models {


// Standard gravity, m/s^2: the conventional value, 9.80665, of the General Conference on Weights and Measures (1901), 3rd CGPM,
// declaration 2, item 3 (980.665 cm/s^2). The compensation blocks and the simulation plants take it from here, so the two agree.
template<std::floating_point T>
constexpr T StandardGravity() {
	return static_cast<T>(9.80665);
}


}
