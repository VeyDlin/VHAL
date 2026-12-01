#pragma once
#include <VHAL.h>
#include <Utilities/Math/Tuning/Gains.h>
#include <Utilities/Math/Tuning/Model/Fopdt.h>
#include <concepts>


// The tuning rules: each is a function of the form and the number type. The rules of the ultimate point (Ziegler-Nichols and
// Tyreus-Luyben) take the ultimate gain Ku and the ultimate period Pu, and return the gains in the parallel form. The SIMC rule takes
// a first-order plus dead time model and a closed-loop time constant.
//
// The charts of the ultimate-point rules are as restated by Co (Michigan Technological University, open page) for Ziegler and Nichols
// (1942) and Tyreus and Luyben (1992). The series form Kc (tauI s + 1) (tauD s + 1) / (tauI s) is converted to the parallel form by
// matching the coefficients of s^-1, s^0 and s^1: Kp = Kc (tauI + tauD) / tauI, Ki = Kc / tauI, Kd = Kc tauD.
//
// The SIMC rule is Skogestad (2003), eqs. (23) and (24), for the first-order plus dead time process: Kc = tau1 / (K (tauc + theta)),
// tauI = min(tau1, 4 (tauc + theta)). Its PID form needs a second time constant, which the model does not carry, so only PI is given.
namespace Tuning {


namespace Rule {


// Ziegler and Nichols as restated in the chart of Co: P Kp = Ku / 2; PI Kp = Ku / 2.2, Ti = Pu / 1.2; PID Kp = Ku / 1.7, Ti = Pu / 2,
// Td = Pu / 8.
template<std::floating_point RealType, Form Shape>
Gains<RealType, Shape> ZieglerNichols(RealType ultimateGain, RealType ultimatePeriod) {
	SystemAssert(ultimateGain > RealType(0));
	SystemAssert(ultimatePeriod > RealType(0));

	Gains<RealType, Shape> gains;
	if constexpr (Shape == Form::P) {
		gains.proportional = ultimateGain / RealType(2);
	} else if constexpr (Shape == Form::PI) {
		gains.proportional = ultimateGain / RealType(2.2);
		gains.integral = gains.proportional * RealType(1.2) / ultimatePeriod;
	} else {
		gains.proportional = ultimateGain / RealType(1.7);
		gains.integral = gains.proportional * RealType(2) / ultimatePeriod;
		gains.derivative = gains.proportional * ultimatePeriod / RealType(8);
	}
	return gains;
}


// Tyreus and Luyben as restated in the chart of Co: PI Kp = Ku / 3.2, Ti = 2.2 Pu; PID Kp = Ku / 2.2, Ti = 2.2 Pu, Td = Pu / 6.3.
// The chart gives no proportional-only rule.
template<std::floating_point RealType, Form Shape>
Gains<RealType, Shape> TyreusLuyben(RealType ultimateGain, RealType ultimatePeriod) {
	static_assert(Shape != Form::P, "Tyreus-Luyben has no proportional-only rule: use PI or PID");
	SystemAssert(ultimateGain > RealType(0));
	SystemAssert(ultimatePeriod > RealType(0));

	Gains<RealType, Shape> gains;
	if constexpr (Shape == Form::PI) {
		gains.proportional = ultimateGain / RealType(3.2);
	} else {
		gains.proportional = ultimateGain / RealType(2.2);
		gains.derivative = gains.proportional * ultimatePeriod / RealType(6.3);
	}
	gains.integral = gains.proportional / (RealType(2.2) * ultimatePeriod);
	return gains;
}


// SIMC (Skogestad 2003) for the first-order plus dead time model: Kp = tau1 / (K (tauc + theta)), Ki = Kp / tauI with
// tauI = min(tau1, 4 (tauc + theta)). The closed-loop time constant tauc must be positive; the gain of the model must be positive.
template<std::floating_point RealType, Form Shape>
Gains<RealType, Shape> Simc(const Fopdt<RealType>& model, RealType closedLoopTimeConstant) {
	static_assert(Shape == Form::PI, "SIMC here is the PI rule: the PID rule needs a second-order model");
	SystemAssert(closedLoopTimeConstant > RealType(0));

	const RealType responseTime = closedLoopTimeConstant + model.deadTime;
	const RealType fourResponseTime = RealType(4) * responseTime;
	RealType integralTime = model.timeConstant;
	if (fourResponseTime < integralTime) {
		integralTime = fourResponseTime;
	}

	Gains<RealType, Shape> gains;
	gains.proportional = model.timeConstant / (model.gain * responseTime);
	gains.integral = gains.proportional / integralTime;
	return gains;
}


}


}
