#pragma once
#include <VHAL.h>
#include <concepts>


namespace Tuning {


// The form of a rule's gains: which terms the rule gives. The form is part of the type of the gains, so ApplyGains can refuse a controller
// that lacks a term the form uses, at compile time.
enum class Form {
	P,
	PI,
	PID
};


// The gains a rule returns, in the parallel form that PID::Controller stores: integral is Ki = Kp / Ti and derivative is Kd = Kp Td. A
// field the form does not use is zero, as the rules return it, and ApplyGains sets the controller's module of that term to zero.
template<std::floating_point RealType, Form Shape = Form::PID>
struct Gains {
	RealType proportional = RealType(0);
	RealType integral = RealType(0);
	RealType derivative = RealType(0);
};


}
