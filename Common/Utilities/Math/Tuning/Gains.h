#pragma once
#include <VHAL.h>
#include <concepts>


namespace Tuning {


// The gains a rule returns, in the parallel form that PID::Controller stores: integral is Ki = Kp / Ti and derivative is Kd = Kp Td.
// A field the form does not use is zero.
template<std::floating_point RealType>
struct Gains {
	RealType proportional = RealType(0);
	RealType integral = RealType(0);
	RealType derivative = RealType(0);
};


}
