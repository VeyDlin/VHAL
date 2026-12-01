#pragma once
#include <VHAL.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Math/Tuning/Gains.h>
#include <concepts>


namespace Tuning {


// A controller that takes the three gains of a rule through the refusing setters and their checks: a PID controller with the proportional,
// the integral and the derivative module. A controller without one of them, or with a gain schedule, does not satisfy the concept, so a
// gain is never skipped without a message.
template<typename Controller, typename RealType>
concept GainSetters = requires(Controller& controller, RealType value) {
	controller.CheckProportional(value);
	controller.CheckIntegral(value);
	controller.CheckDerivative(value);
	controller.SetProportional(value);
	controller.SetIntegral(value);
	controller.SetDerivative(value);
};


// Applies the gains of a rule to a PID::Controller through its refusing setters. The three values are checked first, with the Check
// functions, which give the answer of the Set functions without setting anything. Only when all three checks pass are the gains set, so a
// refusal of any one keeps all the old gains, and the result is the first refusal (R1).
template<typename Controller, std::floating_point RealType>
requires GainSetters<Controller, RealType>
ResultStatus ApplyGains(Controller& controller, const Gains<RealType>& gains) {
	const ResultStatus proportional = controller.CheckProportional(gains.proportional);
	if (proportional != ResultStatus::ok) {
		return proportional;
	}

	const ResultStatus integral = controller.CheckIntegral(gains.integral);
	if (integral != ResultStatus::ok) {
		return integral;
	}

	const ResultStatus derivative = controller.CheckDerivative(gains.derivative);
	if (derivative != ResultStatus::ok) {
		return derivative;
	}

	// Each Set function gives the answer of its Check function, which has passed, so the sets do not refuse.
	static_cast<void>(controller.SetProportional(gains.proportional));
	static_cast<void>(controller.SetIntegral(gains.integral));
	static_cast<void>(controller.SetDerivative(gains.derivative));
	return ResultStatus::ok;
}


}
