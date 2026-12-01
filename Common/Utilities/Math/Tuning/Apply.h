#pragma once
#include <VHAL.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Math/Tuning/Gains.h>
#include <concepts>


namespace Tuning {


// A controller with the proportional module and no gain schedule: its gain is a constant, and its Check and Set functions exist.
template<typename Controller, typename RealType>
concept HasProportional = requires(Controller& controller, RealType value) {
	controller.CheckProportional(value);
	controller.SetProportional(value);
};


// A controller with the integral module and no gain schedule.
template<typename Controller, typename RealType>
concept HasIntegral = requires(Controller& controller, RealType value) {
	controller.CheckIntegral(value);
	controller.SetIntegral(value);
};


// A controller with the derivative module and no gain schedule.
template<typename Controller, typename RealType>
concept HasDerivative = requires(Controller& controller, RealType value) {
	controller.CheckDerivative(value);
	controller.SetDerivative(value);
};


// Applies the gains of a rule to a PID::Controller through its refusing setters. The form of the gains says which terms the rule uses: a
// P rule sets the proportional gain, a PI rule the proportional and the integral gain, and a PID rule all three. A module that the form
// does not use, and that the controller has, is set to zero, so a PI rule on a PID controller leaves its derivative gain at zero and a
// P rule on a PI controller leaves its integral gain at zero. The module that the form uses must be in the controller: a missing module is
// a compile error with its message, and so is a gain-scheduled controller, which takes its gains from its table.
//
// The values are checked first, with the Check functions, which give the answer of the Set functions without setting anything. Only when
// all the checks pass are the gains set, so a refusal of any one keeps all the old gains. The result is the first refusal, so the caller
// sees the first bad value.
template<typename Controller, std::floating_point RealType, Form Shape>
ResultStatus ApplyGains(Controller& controller, const Gains<RealType, Shape>& gains) {
	static_assert(HasProportional<Controller, RealType>,
		"ApplyGains: the controller has no constant proportional gain: a gain-scheduled controller is refused, and so is a controller without the proportional module");
	if constexpr (Shape != Form::P) {
		static_assert(HasIntegral<Controller, RealType>,
			"ApplyGains: a PI or PID rule needs the integral module of the controller");
	}
	if constexpr (Shape == Form::PID) {
		static_assert(HasDerivative<Controller, RealType>,
			"ApplyGains: a PID rule needs the derivative module of the controller: a PI controller takes the PI rules");
	}

	// The value of a term the form does not use is zero, which the controller's module then takes.
	RealType integral = RealType(0);
	RealType derivative = RealType(0);
	if constexpr (Shape != Form::P) {
		integral = gains.integral;
	}
	if constexpr (Shape == Form::PID) {
		derivative = gains.derivative;
	}

	const ResultStatus proportional = controller.CheckProportional(gains.proportional);
	if (proportional != ResultStatus::ok) {
		return proportional;
	}

	if constexpr (HasIntegral<Controller, RealType>) {
		const ResultStatus integralStatus = controller.CheckIntegral(integral);
		if (integralStatus != ResultStatus::ok) {
			return integralStatus;
		}
	}

	if constexpr (HasDerivative<Controller, RealType>) {
		const ResultStatus derivativeStatus = controller.CheckDerivative(derivative);
		if (derivativeStatus != ResultStatus::ok) {
			return derivativeStatus;
		}
	}

	// Each Set function gives the answer of its Check function, which has passed, so the sets do not refuse.
	static_cast<void>(controller.SetProportional(gains.proportional));
	if constexpr (HasIntegral<Controller, RealType>) {
		static_cast<void>(controller.SetIntegral(integral));
	}
	if constexpr (HasDerivative<Controller, RealType>) {
		static_cast<void>(controller.SetDerivative(derivative));
	}
	return ResultStatus::ok;
}


}
